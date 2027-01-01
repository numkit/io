// src/archive.cpp
//
// Archive and compression builtins (zip, unzip, gzip, gunzip) backed by keel::compress.

#include "io_internal.hpp"

#include <keel/archive/zip.h>
#include <keel/array.h>
#include <keel/compress.h>
#include <keel/core.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/sys/vfs.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>

namespace numkit::io {

namespace {

keel::Array<keel::String> extractPathList(const Value &v, keel::StringRef fnName)
{
    keel::Array<keel::String> out;
    if (v.type() == ValueType::STRING) {
        for (keel::usize i = 0u; i < v.numel(); ++i)
            out.push_back(keel::String::from(strings::elemRef(v, i)));
        return out;
    }
    if (v.isText()) {
        out.push_back(v.toString());
        return out;
    }
    if (v.isCell()) {
        for (keel::usize i = 0u; i < v.numel(); ++i) {
            const Value &el = cells::at(v, i);
            if (!el.isText()) {
                throw Error(keel::format("{}: file list elements must be character vectors or strings", fnName),
                            0, 0, fnName, "", keel::format("nk:{}:invalidFileList", fnName));
            }
            out.push_back(el.toString());
        }
        return out;
    }
    throw Error(keel::format("{}: files argument must be a character vector, string array, or cell array of character vectors", fnName),
                0, 0, fnName, "", keel::format("nk:{}:invalidInput", fnName));
}

Value makeCellStrList(const keel::Array<keel::String> &items, keel::Allocator *mr)
{
    Value cell = cells::create(1u, items.size(), mr);
    for (keel::usize i = 0u; i < items.size(); ++i)
        cells::atMut(cell, i) = Value::fromString(items[i].as_ref(), mr);
    return cell;
}

keel::Array<keel::String> expandPathItem(const FsContext &fsc,
                                         keel::StringRef item,
                                         keel::StringRef rootFolder)
{
    keel::Array<keel::String> out;
    if (!detail::hasWildcard(item)) {
        out.push_back(keel::String::from(item));
        return out;
    }
    const keel::String norm = keel::path_normalize(item);
    const keel::StringRef dirPart = keel::path_dirname(norm.as_ref());
    const keel::StringRef patPart = keel::path_basename(norm.as_ref());

    keel::String searchDir;
    if (rootFolder.empty()) {
        searchDir = dirPart.empty() ? keel::String::from(".") : keel::String::from(dirPart);
    } else {
        searchDir = dirPart.empty()
            ? keel::String::from(rootFolder)
            : keel::path_join(rootFolder, dirPart);
    }

    const auto res = fsc.resolvePath(searchDir.as_ref());
    if (!res.fs) return out;
    const auto st = res.fs->stat(res.path.as_ref());
    if (!st.has_value() || st->kind != FileStat::Kind::Directory) return out;

    const auto entries = res.fs->listDir(res.path.as_ref());
    for (const auto &e : entries) {
        if (e.name == "." || e.name == "..") continue;
        if (detail::globMatch(patPart, e.name.as_ref())) {
            keel::String matched = (dirPart.empty() || dirPart == ".")
                ? e.name.clone()
                : keel::path_join(dirPart, e.name.as_ref());
            out.push_back(keel::move(matched));
        }
    }
    return out;
}

bool hasSuffixIgnoreCase(keel::StringRef s, keel::StringRef suffix) noexcept
{
    if (s.size() < suffix.size()) return false;
    const keel::usize off = s.size() - suffix.size();
    for (keel::usize i = 0u; i < suffix.size(); ++i) {
        keel::u8 a = keel::as<keel::u8>(s[off + i]);
        keel::u8 b = keel::as<keel::u8>(suffix[i]);
        if (a >= 'A' && a <= 'Z') a = keel::as<keel::u8>(a + 32u);
        if (b >= 'A' && b <= 'Z') b = keel::as<keel::u8>(b + 32u);
        if (a != b) return false;
    }
    return true;
}

void ensureParentDirs(VirtualFS &fs, keel::StringRef filePath)
{
    const keel::String norm = keel::path_normalize(filePath);
    const keel::StringRef dir = keel::path_dirname(norm.as_ref());
    if (dir.empty() || dir == "." || dir == "/") return;
    if (fs.exists(dir)) return;

    keel::String cur;
    keel::usize pos = 0u;
    if (!dir.empty() && dir[0] == '/') {
        cur.push_back('/');
        pos = 1u;
    } else if (dir.size() >= 2u && dir[1] == ':') {
        cur.append(dir.substr(0u, 2u));
        pos = 2u;
        if (pos < dir.size() && dir[pos] == '/') {
            cur.push_back('/');
            ++pos;
        }
    }
    while (pos < dir.size()) {
        const keel::usize slash = dir.find('/', pos);
        const keel::StringRef seg = (slash == keel::kInvalidIndex) ? dir.substr(pos) : dir.substr(pos, slash - pos);
        if (!seg.empty()) {
            if (!cur.empty() && cur[cur.size() - 1u] != '/') cur.push_back('/');
            cur.append(seg);
            if (!fs.exists(cur.as_ref())) {
                try { fs.mkdir(cur.as_ref()); } catch (...) {}
            }
        }
        if (slash == keel::kInvalidIndex) break;
        pos = slash + 1u;
    }
}

void addPathToZip(VirtualFS &fs,
                  keel::StringRef fsPath,
                  keel::StringRef archiveRelPath,
                  keel::archive::ZipWriter &zw,
                  keel::Array<keel::String> &addedEntries)
{
    const auto st = fs.stat(fsPath);
    if (!st.has_value()) {
        throw Error(keel::format("zip: file or folder '{}' does not exist", fsPath),
                    0, 0, "zip", "", "nk:zip:fileNotFound");
    }
    if (st->kind == FileStat::Kind::Directory) {
        const auto children = fs.listDir(fsPath);
        if (children.empty()) {
            keel::String dirEntry = keel::String::from(archiveRelPath);
            if (!dirEntry.empty() && dirEntry[dirEntry.size() - 1u] != '/') dirEntry.push_back('/');
            if (!dirEntry.empty()) {
                keel::discard(zw.add_directory(dirEntry.as_ref()));
                addedEntries.push_back(keel::move(dirEntry));
            }
            return;
        }
        for (const auto &ch : children) {
            if (ch.name == "." || ch.name == "..") continue;
            const keel::String childFs = keel::path_join(fsPath, ch.name.as_ref());
            const keel::String childRel = archiveRelPath.empty()
                ? ch.name.clone()
                : keel::path_join(archiveRelPath, ch.name.as_ref());
            addPathToZip(fs, childFs.as_ref(), childRel.as_ref(), zw, addedEntries);
        }
        return;
    }

    const keel::String bytes = fs.readFileBytes(fsPath);
    const keel::ArrayRef<keel::u8> raw(reinterpret_cast<const keel::u8 *>(bytes.data()), bytes.size());
    const keel::Error err = zw.add_file(archiveRelPath, raw, 6);
    if (!err.is_ok()) {
        throw Error(keel::format("zip: failed to add '{}'", archiveRelPath),
                    0, 0, "zip", "", "nk:zip:writeFailed");
    }
    addedEntries.push_back(keel::String::from(archiveRelPath));
}

} // namespace

void zip(const Value &zipfile, const Value &files, const Value &rootfolder,
         FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!zipfile.isText()) {
        throw Error("zip: archive filename must be a character vector or string",
                    0, 0, "zip", "", "nk:zip:invalidFilename");
    }
    const FsContext &fsc = detail::effectiveFs(fs);

    keel::String zipName = zipfile.toString();
    if (!hasSuffixIgnoreCase(zipName.as_ref(), ".zip")) {
        zipName.append(".zip");
    }
    const keel::Array<keel::String> fileList = extractPathList(files, "zip");

    keel::String rootFolder;
    if (!rootfolder.isUnset()) {
        if (!rootfolder.isText()) {
            throw Error("zip: rootfolder must be a character vector or string",
                        0, 0, "zip", "", "nk:zip:invalidRootFolder");
        }
        rootFolder = rootfolder.toString();
    }

    keel::archive::ZipWriter zw;
    keel::Array<keel::String> addedEntries;

    for (const auto &rawItem : fileList) {
        const keel::Array<keel::String> expanded = expandPathItem(fsc, rawItem.as_ref(), rootFolder.as_ref());
        if (expanded.empty()) {
            throw Error(keel::format("zip: no files matching '{}'", rawItem),
                        0, 0, "zip", "", "nk:zip:fileNotFound");
        }
        for (const auto &item : expanded) {
            const keel::String fullInput = rootFolder.empty()
                ? item.clone()
                : keel::path_join(rootFolder.as_ref(), item.as_ref());
            const auto resolved = fsc.resolvePath(fullInput.as_ref());
            if (!resolved.fs) {
                throw Error(keel::format("zip: cannot resolve path '{}'", fullInput),
                            0, 0, "zip", "", "nk:zip:fileNotFound");
            }

            keel::String relPath = keel::path_normalize(item.as_ref());
            if (keel::path_is_absolute(relPath.as_ref()) || !keel::archive::is_safe_zip_path(relPath.as_ref())) {
                relPath = keel::String::from(keel::path_basename(relPath.as_ref()));
            }
            addPathToZip(*resolved.fs, resolved.path.as_ref(), relPath.as_ref(), zw, addedEntries);
        }
    }

    const keel::Array<keel::u8> archive = zw.finish();
    const auto outRes = fsc.resolvePath(zipName.as_ref());
    if (!outRes.fs) {
        throw Error(keel::format("zip: cannot resolve output archive '{}'", zipName),
                    0, 0, "zip", "", "nk:zip:writeFailed");
    }
    ensureParentDirs(*outRes.fs, outRes.path.as_ref());
    const keel::StringRef outView = keel::StringRef(reinterpret_cast<const char *>(archive.data()), archive.size());
    try {
        outRes.fs->writeFileBytes(outRes.path.as_ref(), outView);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("zip: failed to write '{}': {}", zipName, e.what()),
                    0, 0, "zip", "", "nk:zip:writeFailed");
    }

    if (!outs.empty()) {
        outs[0] = makeCellStrList(addedEntries, mr);
    }
}

void unzip(const Value &zipfile, const Value &outfolder,
           FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!zipfile.isText()) {
        throw Error("unzip: archive filename must be a character vector or string",
                    0, 0, "unzip", "", "nk:unzip:invalidFilename");
    }
    const FsContext &fsc = detail::effectiveFs(fs);

    const keel::String zipName = zipfile.toString();
    auto inRes = fsc.resolvePath(zipName.as_ref());
    if ((!inRes.fs || !inRes.fs->exists(inRes.path.as_ref())) && !hasSuffixIgnoreCase(zipName.as_ref(), ".zip")) {
        keel::String withExt = zipName.clone();
        withExt.append(".zip");
        auto alt = fsc.resolvePath(withExt.as_ref());
        if (alt.fs && alt.fs->exists(alt.path.as_ref())) {
            inRes = keel::move(alt);
        }
    }
    if (!inRes.fs || !inRes.fs->exists(inRes.path.as_ref())) {
        throw Error(keel::format("unzip: archive '{}' not found", zipName),
                    0, 0, "unzip", "", "nk:unzip:fileNotFound");
    }

    keel::String outFolder = keel::String::from(".");
    if (!outfolder.isUnset()) {
        if (!outfolder.isText()) {
            throw Error("unzip: outputfolder must be a character vector or string",
                        0, 0, "unzip", "", "nk:unzip:invalidOutputFolder");
        }
        outFolder = outfolder.toString();
    }
    const auto outBase = fsc.resolvePath(outFolder.as_ref());
    if (!outBase.fs) {
        throw Error(keel::format("unzip: cannot resolve output folder '{}'", outFolder),
                    0, 0, "unzip", "", "nk:unzip:invalidOutputFolder");
    }
    if (!outBase.fs->exists(outBase.path.as_ref())) {
        ensureParentDirs(*outBase.fs, keel::path_join(outBase.path.as_ref(), "_").as_ref());
    }

    const keel::String archiveBytes = inRes.fs->readFileBytes(inRes.path.as_ref());
    const keel::ArrayRef<keel::u8> raw(reinterpret_cast<const keel::u8 *>(archiveBytes.data()), archiveBytes.size());
    auto zrRes = keel::archive::ZipReader::open(raw);
    if (zrRes.is_err()) {
        throw Error(keel::format("unzip: invalid or corrupted ZIP archive '{}'", zipName),
                    0, 0, "unzip", "", "nk:unzip:invalidArchive");
    }
    const auto &zr = zrRes.value();

    keel::Array<keel::String> extractedFiles;
    for (keel::usize i = 0u; i < zr.entry_count(); ++i) {
        const auto &e = zr.entry(i);
        if (!keel::archive::is_safe_zip_path(e.name.as_ref())) {
            throw Error(keel::format("unzip: unsafe archive entry path '{}'", e.name),
                        0, 0, "unzip", "", "nk:unzip:unsafePath");
        }
        keel::String destPath = keel::path_join(outBase.path.as_ref(), e.name.as_ref());
        if (e.is_directory()) {
            ensureParentDirs(*outBase.fs, keel::path_join(destPath.as_ref(), "_").as_ref());
            continue;
        }
        const auto dataRes = zr.extract(i);
        if (dataRes.is_err()) {
            throw Error(keel::format("unzip: failed to extract entry '{}' from '{}'", e.name, zipName),
                        0, 0, "unzip", "", "nk:unzip:corruptEntry");
        }
        ensureParentDirs(*outBase.fs, destPath.as_ref());
        const keel::StringRef payload = keel::StringRef(reinterpret_cast<const char *>(dataRes->data()), dataRes->size());
        try {
            outBase.fs->writeFileBytes(destPath.as_ref(), payload);
        } catch (const keel::Exception &ex) {
            throw Error(keel::format("unzip: failed to write '{}': {}", destPath, ex.what()),
                        0, 0, "unzip", "", "nk:unzip:writeFailed");
        }
        extractedFiles.push_back(keel::move(destPath));
    }

    if (!outs.empty()) {
        outs[0] = makeCellStrList(extractedFiles, mr);
    }
}

void gzip(const Value &files, const Value &outfolder,
          FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    const keel::Array<keel::String> fileList = extractPathList(files, "gzip");
    bool hasOutFolder = false;
    keel::String outFolderPath;
    VirtualFS *outFs = nullptr;
    if (!outfolder.isUnset()) {
        if (!outfolder.isText()) {
            throw Error("gzip: outputfolder must be a character vector or string",
                        0, 0, "gzip", "", "nk:gzip:invalidOutputFolder");
        }
        auto outRes = fsc.resolvePath(outfolder.toString().as_ref());
        if (!outRes.fs) {
            throw Error("gzip: cannot resolve output folder",
                        0, 0, "gzip", "", "nk:gzip:invalidOutputFolder");
        }
        outFolderPath = keel::move(outRes.path);
        outFs = outRes.fs;
        hasOutFolder = true;
    }

    keel::Array<keel::String> createdFiles;
    auto compressOne = [&](VirtualFS &inFs, keel::StringRef inPath) {
        const keel::String bytes = inFs.readFileBytes(inPath);
        const keel::ArrayRef<keel::u8> raw(reinterpret_cast<const keel::u8 *>(bytes.data()), bytes.size());
        keel::compress::GzipOptions gopts{};
        gopts.level = 6;
        gopts.filename = keel::path_basename(inPath);
        const keel::Array<keel::u8> gz = keel::compress::gzip_compress(raw, gopts);

        keel::String destPath;
        VirtualFS *dstFs = hasOutFolder ? outFs : &inFs;
        if (hasOutFolder) {
            keel::String base = keel::String::from(keel::path_basename(inPath));
            base.append(".gz");
            destPath = keel::path_join(outFolderPath.as_ref(), base.as_ref());
        } else {
            destPath = keel::String::from(inPath);
            destPath.append(".gz");
        }
        ensureParentDirs(*dstFs, destPath.as_ref());
        const keel::StringRef payload = keel::StringRef(reinterpret_cast<const char *>(gz.data()), gz.size());
        try {
            dstFs->writeFileBytes(destPath.as_ref(), payload);
        } catch (const keel::Exception &e) {
            throw Error(keel::format("gzip: failed to write '{}': {}", destPath, e.what()),
                        0, 0, "gzip", "", "nk:gzip:writeFailed");
        }
        createdFiles.push_back(keel::move(destPath));
    };

    for (const auto &rawItem : fileList) {
        const keel::Array<keel::String> expanded = expandPathItem(fsc, rawItem.as_ref(), "");
        if (expanded.empty()) {
            throw Error(keel::format("gzip: file '{}' not found", rawItem),
                        0, 0, "gzip", "", "nk:gzip:fileNotFound");
        }
        for (const auto &item : expanded) {
            const auto res = fsc.resolvePath(item.as_ref());
            if (!res.fs) {
                throw Error(keel::format("gzip: file '{}' not found", item),
                            0, 0, "gzip", "", "nk:gzip:fileNotFound");
            }
            const auto st = res.fs->stat(res.path.as_ref());
            if (!st.has_value()) {
                throw Error(keel::format("gzip: file '{}' not found", item),
                            0, 0, "gzip", "", "nk:gzip:fileNotFound");
            }
            if (st->kind == FileStat::Kind::Directory) {
                const auto children = res.fs->listDir(res.path.as_ref());
                for (const auto &ch : children) {
                    if (ch.isDirectory || ch.name == "." || ch.name == "..") continue;
                    const keel::String childPath = keel::path_join(res.path.as_ref(), ch.name.as_ref());
                    compressOne(*res.fs, childPath.as_ref());
                }
            } else {
                compressOne(*res.fs, res.path.as_ref());
            }
        }
    }

    if (!outs.empty()) {
        outs[0] = makeCellStrList(createdFiles, mr);
    }
}

void gunzip(const Value &files, const Value &outfolder,
            FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    const keel::Array<keel::String> fileList = extractPathList(files, "gunzip");
    bool hasOutFolder = false;
    keel::String outFolderPath;
    VirtualFS *outFs = nullptr;
    if (!outfolder.isUnset()) {
        if (!outfolder.isText()) {
            throw Error("gunzip: outputfolder must be a character vector or string",
                        0, 0, "gunzip", "", "nk:gunzip:invalidOutputFolder");
        }
        auto outRes = fsc.resolvePath(outfolder.toString().as_ref());
        if (!outRes.fs) {
            throw Error("gunzip: cannot resolve output folder",
                        0, 0, "gunzip", "", "nk:gunzip:invalidOutputFolder");
        }
        outFolderPath = keel::move(outRes.path);
        outFs = outRes.fs;
        hasOutFolder = true;
    }

    keel::Array<keel::String> extractedFiles;
    auto decompressOne = [&](VirtualFS &inFs, keel::StringRef inPath, keel::StringRef origLabel) {
        const keel::String gzBytes = inFs.readFileBytes(inPath);
        const keel::ArrayRef<keel::u8> raw(reinterpret_cast<const keel::u8 *>(gzBytes.data()), gzBytes.size());
        const auto decRes = keel::compress::gzip_decompress(raw);
        if (decRes.is_err()) {
            throw Error(keel::format("gunzip: invalid or corrupted GZIP file '{}'", origLabel),
                        0, 0, "gunzip", "", "nk:gunzip:invalidArchive");
        }

        const keel::StringRef base = keel::path_basename(inPath);
        keel::String outBaseName = hasSuffixIgnoreCase(base, ".gz")
            ? keel::String::from(base.substr(0u, base.size() - 3u))
            : keel::String::from(base);
        if (outBaseName.empty()) outBaseName = keel::String::from("gunzip_output");

        VirtualFS *dstFs = hasOutFolder ? outFs : &inFs;
        keel::String destPath;
        if (hasOutFolder) {
            destPath = keel::path_join(outFolderPath.as_ref(), outBaseName.as_ref());
        } else {
            const keel::StringRef dir = keel::path_dirname(inPath);
            destPath = dir.empty() ? outBaseName.clone() : keel::path_join(dir, outBaseName.as_ref());
        }
        ensureParentDirs(*dstFs, destPath.as_ref());
        const keel::StringRef payload = keel::StringRef(reinterpret_cast<const char *>(decRes->data()), decRes->size());
        try {
            dstFs->writeFileBytes(destPath.as_ref(), payload);
        } catch (const keel::Exception &e) {
            throw Error(keel::format("gunzip: failed to write '{}': {}", destPath, e.what()),
                        0, 0, "gunzip", "", "nk:gunzip:writeFailed");
        }
        extractedFiles.push_back(keel::move(destPath));
    };

    for (const auto &rawItem : fileList) {
        const keel::Array<keel::String> expanded = expandPathItem(fsc, rawItem.as_ref(), "");
        if (expanded.empty()) {
            throw Error(keel::format("gunzip: file '{}' not found", rawItem),
                        0, 0, "gunzip", "", "nk:gunzip:fileNotFound");
        }
        for (const auto &item : expanded) {
            auto res = fsc.resolvePath(item.as_ref());
            if ((!res.fs || !res.fs->exists(res.path.as_ref())) && !hasSuffixIgnoreCase(item.as_ref(), ".gz")) {
                keel::String withExt = item.clone();
                withExt.append(".gz");
                auto alt = fsc.resolvePath(withExt.as_ref());
                if (alt.fs && alt.fs->exists(alt.path.as_ref())) {
                    res = keel::move(alt);
                }
            }
            if (!res.fs || !res.fs->exists(res.path.as_ref())) {
                throw Error(keel::format("gunzip: file '{}' not found", item),
                            0, 0, "gunzip", "", "nk:gunzip:fileNotFound");
            }
            const auto st = res.fs->stat(res.path.as_ref());
            if (st.has_value() && st->kind == FileStat::Kind::Directory) {
                const auto children = res.fs->listDir(res.path.as_ref());
                for (const auto &ch : children) {
                    if (ch.isDirectory || ch.name == "." || ch.name == "..") continue;
                    if (!hasSuffixIgnoreCase(ch.name.as_ref(), ".gz")) continue;
                    const keel::String childPath = keel::path_join(res.path.as_ref(), ch.name.as_ref());
                    decompressOne(*res.fs, childPath.as_ref(), ch.name.as_ref());
                }
            } else {
                decompressOne(*res.fs, res.path.as_ref(), item.as_ref());
            }
        }
    }

    if (!outs.empty()) {
        outs[0] = makeCellStrList(extractedFiles, mr);
    }
}

namespace detail {

void io_zip(const Value &zipfile, const Value &files, const Value &rootfolder,
            PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    zip(zipfile, files, rootfolder, ctxFsMut(ctx), outs, mr);
}

void io_unzip(const Value &zipfile, const Value &outfolder,
              PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    unzip(zipfile, outfolder, ctxFsMut(ctx), outs, mr);
}

void io_gzip(const Value &files, const Value &outfolder,
             PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    gzip(files, outfolder, ctxFsMut(ctx), outs, mr);
}

void io_gunzip(const Value &files, const Value &outfolder,
              PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    gunzip(files, outfolder, ctxFsMut(ctx), outs, mr);
}

} // namespace detail

} // namespace numkit::io
