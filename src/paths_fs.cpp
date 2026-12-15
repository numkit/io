// src/paths_fs.cpp
//
// Path manipulation & filesystem commands:
// filesep, fullfile, fileparts, tempdir, tempname, genpath,
// pwd, cd, mkdir, rmdir, dir, ls, isfile, isfolder, pathsep.

#include "io_internal.hpp"

#include <keel/algo.h>
#include <keel/array.h>
#include <keel/atomic.h>
#include <keel/core.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/process.h>
#include <keel/random.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/time.h>
#include <keel/arena.h>

#include <numkit/sys/vfs.hpp>
#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>
#include <numkit/value/struct_ops.hpp>

namespace numkit::io {

namespace {

constexpr char kPathSepChar = keel::fs_native_sep();

bool isPathSep(char c) noexcept { return c == '/' || c == '\\'; }

keel::StringRef ltrimSep(keel::StringRef s) noexcept
{
    keel::usize start = 0u;
    while (start < s.size() && isPathSep(s[start])) ++start;
    return s.substr(start);
}

Value charValue(keel::Allocator *mr, keel::StringRef s)
{
    if (s.empty())
        return Value::matrix(0u, 0u, ValueType::CHAR, mr);
    auto v = Value::matrix(1u, s.size(), ValueType::CHAR, mr);
    for (keel::usize i = 0u; i < s.size(); ++i)
        v.dataMut<char>()[i] = s[i];
    return v;
}

keel::String joinPathParts(keel::ArrayRef<keel::StringRef> parts, keel::Allocator *mr)
{
    keel::String out(mr);
    for (keel::StringRef p : parts) {
        if (p.empty()) continue;
        if (out.empty()) {
            out.assign(p);
            continue;
        }
        while (!out.empty() && isPathSep(out.back()))
            out.pop_back();
        out.push_back(kPathSepChar);
        out.append(ltrimSep(p));
    }
    return out;
}

template <typename PartT>
Value fullfileImpl(keel::ArrayRef<PartT> parts, keel::Allocator *mr)
{
    if (parts.empty())
        return Value::matrix(0u, 0u, ValueType::CHAR, mr);
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::StringRef> refs(scratch.allocator());
    refs.reserve(parts.size());
    for (const auto &p : parts) refs.push_back(keel::StringRef(p));
    const keel::String joined = joinPathParts(refs.as_ref(), scratch.allocator());
    return charValue(mr, joined.as_ref());
}

void splitFileparts(keel::StringRef path, keel::StringRef &folder,
                    keel::StringRef &name, keel::StringRef &ext) noexcept
{
    keel::usize lastSep = keel::kInvalidIndex;
    for (keel::usize i = path.size(); i-- > 0u;) {
        if (isPathSep(path[i])) {
            lastSep = i;
            break;
        }
    }
    keel::StringRef base;
    if (lastSep == keel::kInvalidIndex) {
        folder = "";
        base = path;
    } else {
        folder = (lastSep == 0u) ? path.substr(0u, 1u) : path.substr(0u, lastSep);
        base = path.substr(lastSep + 1u);
    }
    name = base;
    ext = {};
    if (!base.empty()) {
        const keel::usize dot = base.rfind('.');
        if (dot != keel::kInvalidIndex && dot > 0u) {
            name = base.substr(0u, dot);
            ext = base.substr(dot);
        }
    }
}

void genpathCollect(const FsContext &fs, keel::StringRef dir, keel::String &out)
{
    if (!out.empty())
        out.push_back(';');
    out.append(dir);
    try {
        auto rp = fs.resolvePath(dir);
        if (!rp.fs) return;
        auto entries = rp.fs->listDir(rp.path);
        for (const auto &e : entries) {
            if (!e.isDirectory || e.name.empty()) continue;
            if (e.name[0] == '@' || e.name[0] == '+' || e.name[0] == '.'
                || e.name == "private")
                continue;
            keel::String sub(dir);
            sub.push_back('/');
            sub.append(e.name);
            genpathCollect(fs, sub.as_ref(), out);
        }
    } catch (...) {
    }
}

keel::String getActualCwd(const FsContext *fs, keel::Allocator *mr)
{
    keel::String c(mr);
    if (fs) {
        c = fs->cwd().clone(mr);
        if (c.empty()) {
            try {
                auto rp = fs->resolvePath(".");
                if (rp.fs) c = rp.fs->cwd().clone(mr);
            } catch (...) {
            }
        }
        if (c.empty()) {
            if (auto *nat = fs->findVirtualFS("native"))
                c = nat->cwd().clone(mr);
        }
    }
    if (c.empty()) {
        if (auto *nat = FsContext::defaultNative().findVirtualFS("native"))
            c = nat->cwd().clone(mr);
    }
    return c;
}

Value checkFsKind(const Value &arg, const FsContext *fs, FileStat::Kind want, keel::Allocator *mr)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    auto checkOne = [&](keel::StringRef p) -> bool {
        try {
            auto rp = fsc.resolvePath(p);
            if (!rp.fs) return false;
            auto st = rp.fs->stat(rp.path);
            return st && st->kind == want;
        } catch (...) {
            return false;
        }
    };

    if (arg.type() == ValueType::STRING) {
        Value res = Value::matrix(arg.dims().rows(), arg.dims().cols(), ValueType::LOGICAL, mr);
        for (keel::usize i = 0u; i < arg.numel(); ++i)
            res.logicalSpanMut().data()[i] = checkOne(strings::elemRef(arg, i)) ? 1u : 0u;
        return res;
    }
    if (arg.isText()) {
        return Value::logicalScalar(checkOne(arg.toString().as_ref()), mr);
    }
    if (arg.isCell()) {
        Value res = Value::matrix(arg.dims().rows(), arg.dims().cols(), ValueType::LOGICAL, mr);
        for (keel::usize i = 0u; i < arg.numel(); ++i)
            res.logicalSpanMut().data()[i] = checkOne(cells::at(arg, i).toString().as_ref()) ? 1u : 0u;
        return res;
    }
    return Value::logicalScalar(false, mr);
}

void emitFsStatus(keel::MutArrayRef<Value> outs, bool ok, keel::StringRef msg,
                  keel::StringRef msgid, keel::StringRef fnName, keel::Allocator *mr)
{
    if (outs.empty()) {
        if (!ok)
            throw Error(keel::format("{}: {}", fnName, msg));
        return;
    }
    outs[0] = Value::logicalScalar(ok, mr);
    if (outs.size() > 1u)
        outs[1] = Value::fromString(msg, mr);
    if (outs.size() > 2u)
        outs[2] = Value::fromString(ok ? keel::StringRef("") : msgid, mr);
}

void rmdirRecursive(VirtualFS &vfs, keel::StringRef path)
{
    auto st = vfs.stat(path);
    if (!st || st->kind != FileStat::Kind::Directory)
        throw keel::Exception(keel::format("not a directory or absent: {}", path).c_str());
    auto entries = vfs.listDir(path);
    for (const auto &e : entries) {
        if (e.name == "." || e.name == "..")
            continue;
        keel::String child = keel::String::from(path);
        if (!child.empty() && !isPathSep(child.back()))
            child.push_back('/');
        child.append(e.name.as_ref());
        if (e.isDirectory)
            rmdirRecursive(vfs, child.as_ref());
        else
            vfs.unlink(child.as_ref());
    }
    vfs.rmdir(path);
}

keel::Array<DirEntry> listDirEntries(const Value &targetVal, const FsContext *fs,
                                     keel::Allocator *mr, FsContext::ResolvedPath &outRp)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    const keel::String target = targetVal.isUnset()
                                    ? keel::String(".", mr)
                                    : targetVal.toString();
    keel::Array<DirEntry> entries(mr);
    if (detail::hasWildcard(target.as_ref())) {
        const keel::usize sep = detail::lastSepPos(target.as_ref());
        const keel::StringRef dirPart = (sep == keel::kInvalidIndex)
                                            ? keel::StringRef(".")
                                            : (sep == 0u ? keel::StringRef("/") : target.as_ref().substr(0u, sep));
        const keel::StringRef patPart = (sep == keel::kInvalidIndex)
                                            ? target.as_ref()
                                            : target.as_ref().substr(sep + 1u);
        outRp = fsc.resolvePath(dirPart);
        if (!outRp.fs)
            throw Error(keel::format("dir: cannot resolve '{}'", target));
        auto all = outRp.fs->listDir(outRp.path);
        for (auto &e : all) {
            if ((e.name == "." || e.name == "..") && (patPart.empty() || patPart[0] != '.'))
                continue;
            if (detail::globMatch(patPart, e.name.as_ref()))
                entries.push_back(keel::move(e));
        }
        keel::sort(entries.begin(), entries.end(),
                   [](const DirEntry &a, const DirEntry &b) { return a.name < b.name; });
    } else {
        outRp = fsc.resolvePath(target.as_ref());
        if (!outRp.fs)
            throw Error(keel::format("dir: cannot resolve '{}'", target));
        auto st = outRp.fs->stat(outRp.path);
        if (st && st->kind == FileStat::Kind::File) {
            DirEntry e;
            const keel::StringRef pv = outRp.path.as_ref();
            const keel::usize sep = detail::lastSepPos(pv);
            e.name = keel::String(
                (sep == keel::kInvalidIndex) ? pv : pv.substr(sep + 1u), mr);
            e.isDirectory = false;
            entries.push_back(keel::move(e));
        } else {
            entries = outRp.fs->listDir(outRp.path);
        }
    }
    return entries;
}

} // namespace

Value filesep(keel::Allocator *mr)
{
    const char sep[1] = {kPathSepChar};
    return charValue(mr, keel::StringRef(sep, 1u));
}

Value fullfile(keel::ArrayRef<keel::String> parts, keel::Allocator *mr)
{
    return fullfileImpl(parts, mr);
}

Value fullfile(keel::ArrayRef<keel::StringRef> parts, keel::Allocator *mr)
{
    return fullfileImpl(parts, mr);
}

void fileparts(keel::StringRef path, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    keel::StringRef folder, name, ext;
    splitFileparts(path, folder, name, ext);
    if (!outs.empty()) outs[0] = charValue(mr, folder);
    if (outs.size() > 1u) outs[1] = charValue(mr, name);
    if (outs.size() > 2u) outs[2] = charValue(mr, ext);
}

void fileparts(const Value &path, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (path.type() == ValueType::STRING) {
        if (path.numel() == 1u) {
            keel::StringRef folder, name, ext;
            splitFileparts(strings::elemRef(path, 0u), folder, name, ext);
            if (!outs.empty()) outs[0] = strings::scalar(folder, mr);
            if (outs.size() > 1u) outs[1] = strings::scalar(name, mr);
            if (outs.size() > 2u) outs[2] = strings::scalar(ext, mr);
            return;
        }
        const auto &d = path.dims();
        Value outF = strings::array(d.rows(), d.cols(), mr);
        Value outN = (outs.size() > 1u) ? strings::array(d.rows(), d.cols(), mr) : Value();
        Value outE = (outs.size() > 2u) ? strings::array(d.rows(), d.cols(), mr) : Value();
        for (keel::usize i = 0u; i < path.numel(); ++i) {
            keel::StringRef folder, name, ext;
            splitFileparts(strings::elemRef(path, i), folder, name, ext);
            strings::elemSet(outF, i, folder);
            if (outs.size() > 1u) strings::elemSet(outN, i, name);
            if (outs.size() > 2u) strings::elemSet(outE, i, ext);
        }
        if (!outs.empty()) outs[0] = keel::move(outF);
        if (outs.size() > 1u) outs[1] = keel::move(outN);
        if (outs.size() > 2u) outs[2] = keel::move(outE);
        return;
    }
    const keel::String s = detail::requireTextArg(
        path, "fileparts: requires a string path", "fileparts", "nk:fileparts:nargin");
    fileparts(s.as_ref(), outs, mr);
}

Value tempdir(FsContext *fs, keel::Allocator *mr)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    keel::String td(mr);
    FsContext::ResolvedPath resolved{};
    try {
        resolved = fsc.resolvePath(".");
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (resolved.fs) {
        try { td = resolved.fs->tempArea(); } catch (...) { td.clear(); }
    }
    if (td.empty()) {
        auto p = keel::fs_temp_dir(mr);
        if (p.is_ok()) td.assign(p->as_ref());
    }
    if (!td.empty() && !isPathSep(td.back()))
        td.push_back(kPathSepChar);
    return charValue(mr, td.as_ref());
}

Value tempname(const Value &dir, FsContext *fs, keel::Allocator *mr)
{
    static keel::Atomic<keel::u64> counter{0u};
    const keel::u64 n = counter.fetch_add(1u, keel::MemoryOrder::Relaxed);
    const keel::u64 pid = keel::process_id();
    const keel::u64 ns = keel::monotonic_ns();

    static thread_local keel::random::Xoshiro256PlusPlus rng = []() {
        auto r = keel::random::Xoshiro256PlusPlus::from_os();
        if (r.is_ok()) return r.value();
        return keel::random::Xoshiro256PlusPlus(
            keel::as<keel::u64>(keel::wall_clock_ns()) ^ (keel::process_id() * 0x9E3779B97F4A7C15ULL));
    }();
    const keel::u64 r = rng.next_u64();

    keel::String out;
    if (!dir.isUnset()) {
        if (!dir.isText())
            throw Error("tempname: directory argument must be text",
                        0, 0, "tempname", "", "numkit:tempname:badDir");
        out = dir.toString();
        if (!out.empty() && !isPathSep(out.back()))
            out.push_back(kPathSepChar);
    }
    if (out.empty())
        out = tempdir(fs, mr).toString();
    char hexBuf[32];
    out.append("tp");
    out.append(keel::format_u64_to(pid, 16, false, hexBuf));
    out.push_back('_');
    out.append(keel::format_u64_to(ns, 16, false, hexBuf));
    out.push_back('_');
    out.append(keel::format_u64_to(r, 16, false, hexBuf));
    out.push_back('_');
    out.append(keel::format_u64_to(n, 16, false, hexBuf));
    return charValue(mr, out.as_ref());
}

Value tempname(FsContext *fs, keel::Allocator *mr)
{
    return tempname(Value(), fs, mr);
}

Value genpath(keel::StringRef dir, FsContext *fs, keel::Allocator *mr)
{
    const FsContext &fsc = detail::effectiveFs(fs);
    keel::String result(mr);
    genpathCollect(fsc, dir, result);
    return Value::fromString(result.as_ref(), mr);
}

Value pathsep(keel::Allocator *mr)
{
    const char sep[1] = {keel::fs_path_list_sep()};
    return Value::fromString(keel::StringRef(sep, 1u), mr);
}

Value pwd(FsContext *fs, keel::Allocator *mr)
{
    const keel::String c = getActualCwd(fs, mr);
    return Value::fromString(c.as_ref(), mr);
}

Value cd(const Value &dir, FsContext *fs, keel::Allocator *mr)
{
    if (dir.isUnset())
        return pwd(fs, mr);
    if (!dir.isText())
        throw Error("cd: directory must be a string");
    const keel::String target = dir.toString();
    auto rp = detail::effectiveFs(fs).resolvePath(target.as_ref());
    if (!rp.fs)
        throw Error(keel::format("cd: cannot resolve '{}'", target));
    auto st = rp.fs->stat(rp.path);
    if (!st || st->kind != FileStat::Kind::Directory)
        throw Error(keel::format("cd: not a directory: {}", target));
    const keel::String prev = getActualCwd(fs, mr);
    if (fs)
        fs->setCwd(rp.path);
    return Value::fromString(prev.as_ref(), mr);
}

void mkdir(const Value &first, const Value &second, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!first.isText())
        throw Error("mkdir requires a directory name");
    keel::String p = first.toString();
    if (!second.isUnset()) {
        if (!second.isText())
            throw Error("mkdir: folder name must be a string");
        const keel::String name = second.toString();
        if (!p.empty() && !isPathSep(p.back()))
            p.push_back('/');
        p.append(name);
    }
    auto rp = detail::effectiveFs(fs).resolvePath(p.as_ref());
    if (!rp.fs)
        throw Error(keel::format("mkdir: cannot resolve '{}'", p));
    bool ok = true;
    keel::String msg(mr);
    try {
        rp.fs->mkdir(rp.path);
    } catch (const keel::Exception &e) {
        ok = false;
        msg.assign(e.what());
    }
    emitFsStatus(outs, ok, msg.as_ref(), "nk:mkdir:failed", "mkdir", mr);
}

void rmdir(const Value &dir, keel::ArrayRef<Value> opts, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 2u, "rmdir");
    if (!dir.isText())
        throw Error("rmdir requires a directory name");
    bool recursive = false;
    if (!opts.empty()) {
        if (!opts[0].isText() || !opts[0].toString().equals_ignore_ascii_case("s"))
            throw Error("rmdir: second argument must be 's'");
        recursive = true;
    }
    const keel::String p = dir.toString();
    auto rp = detail::effectiveFs(fs).resolvePath(p.as_ref());
    if (!rp.fs)
        throw Error(keel::format("rmdir: cannot resolve '{}'", p));
    bool ok = true;
    keel::String msg(mr);
    try {
        if (recursive)
            rmdirRecursive(*rp.fs, rp.path.as_ref());
        else
            rp.fs->rmdir(rp.path);
    } catch (const keel::Exception &e) {
        ok = false;
        msg.assign(e.what());
    }
    emitFsStatus(outs, ok, msg.as_ref(), "nk:rmdir:failed", "rmdir", mr);
}

Value dir(const Value &target, FsContext *fs, keel::Allocator *mr)
{
    FsContext::ResolvedPath rp;
    auto entries = listDirEntries(target, fs, mr, rp);
    if (entries.empty())
        return structs::create(mr);
    Value arr = structs::createArray(entries.size(), 1u, mr);
    for (keel::usize i = 0u; i < entries.size(); ++i) {
        auto &fields = structs::arrayElemMut(arr, i);
        fields.put(keel::String("name", mr), Value::fromString(entries[i].name, mr));
        fields.put(keel::String("folder", mr), Value::fromString(rp.path, mr));
        fields.put(keel::String("isdir", mr), Value::logicalScalar(entries[i].isDirectory, mr));
        keel::String full = rp.path.clone(mr);
        if (!full.empty() && !isPathSep(full.back()))
            full.push_back('/');
        full.append(entries[i].name);
        auto est = rp.fs->stat(full);
        fields.put(keel::String("bytes", mr), Value::scalar(est ? keel::as<keel::f64>(est->size) : 0.0, mr));
        fields.put(keel::String("datenum", mr), Value::scalar(est ? keel::as<keel::f64>(est->mtime) : 0.0, mr));
        fields.put(keel::String("date", mr), Value::fromString("", mr));
    }
    return arr;
}

Value isfile(const Value &path, FsContext *fs, keel::Allocator *mr)
{
    return checkFsKind(path, fs, FileStat::Kind::File, mr);
}

Value isfolder(const Value &path, FsContext *fs, keel::Allocator *mr)
{
    return checkFsKind(path, fs, FileStat::Kind::Directory, mr);
}

namespace detail {

Value io_filesep(keel::Allocator *mr) { return filesep(mr); }

Value io_fullfile(keel::ArrayRef<Value> opts, keel::Allocator *mr)
{
    if (opts.empty())
        return Value::matrix(0u, 0u, ValueType::CHAR, mr);

    bool anyString = false;
    bool anyCell = false;
    keel::usize outRows = 1u, outCols = 1u;
    bool hasShape = false;

    for (const auto &a : opts) {
        if (a.type() == ValueType::STRING) {
            anyString = true;
            if (a.numel() > 1u) {
                if (hasShape && (a.dims().rows() != outRows || a.dims().cols() != outCols))
                    throw Error("fullfile: incompatible input dimensions", 0, 0, "fullfile", "", "nk:fullfile:badDim");
                outRows = a.dims().rows();
                outCols = a.dims().cols();
                hasShape = true;
            }
        } else if (a.isCell()) {
            anyCell = true;
            if (a.numel() == 0u)
                return cells::create(a.dims().rows(), a.dims().cols(), mr);
            if (hasShape && (a.dims().rows() != outRows || a.dims().cols() != outCols))
                throw Error("fullfile: incompatible cell dimensions", 0, 0, "fullfile", "", "nk:fullfile:badDim");
            outRows = a.dims().rows();
            outCols = a.dims().cols();
            hasShape = true;
        } else if (!a.isText()) {
            throw Error("fullfile: all arguments must be strings or cell arrays of strings",
                        0, 0, "fullfile", "", "nk:fullfile:badArg");
        }
    }

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    const keel::usize nOut = outRows * outCols;
    auto buildAt = [&](keel::usize idx) -> keel::String {
        keel::Array<keel::String> owned(scratch.allocator());
        keel::Array<keel::StringRef> refs(scratch.allocator());
        owned.reserve(opts.size());
        refs.reserve(opts.size());
        for (const auto &a : opts) {
            if (a.isCell()) {
                const Value &el = (a.numel() == 1u) ? cells::at(a, 0u) : cells::at(a, idx);
                if (!el.isText())
                    throw Error("fullfile: cell elements must be text", 0, 0, "fullfile", "", "nk:fullfile:badArg");
                owned.push_back(el.toString());
            } else if (a.type() == ValueType::STRING && a.numel() > 1u) {
                owned.push_back(keel::String::from(strings::elemRef(a, idx), scratch.allocator()));
            } else {
                owned.push_back(a.toString());
            }
            refs.push_back(owned.back().as_ref());
        }
        return joinPathParts(refs.as_ref(), scratch.allocator());
    };

    if (!anyCell && !anyString)
        return charValue(mr, buildAt(0u).as_ref());
    if (!anyCell && anyString) {
        if (nOut == 1u)
            return strings::scalar(buildAt(0u).as_ref(), mr);
        Value out = strings::array(outRows, outCols, mr);
        for (keel::usize i = 0u; i < nOut; ++i)
            strings::elemSet(out, i, buildAt(i).as_ref());
        return out;
    }
    if (anyString) {
        Value out = strings::array(outRows, outCols, mr);
        for (keel::usize i = 0u; i < nOut; ++i)
            strings::elemSet(out, i, buildAt(i).as_ref());
        return out;
    }
    Value out = cells::create(outRows, outCols, mr);
    for (keel::usize i = 0u; i < nOut; ++i)
        cells::atMut(out, i) = charValue(mr, buildAt(i).as_ref());
    return out;
}

Value io_tempdir(PluginContext *ctx, keel::Allocator *mr) { return tempdir(ctxFsMut(ctx), mr); }

Value io_tempname(const Value &dir, PluginContext *ctx, keel::Allocator *mr) { return tempname(dir, ctxFsMut(ctx), mr); }

Value io_genpath(const Value &dirVal, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String root = requireTextArg(
        dirVal, "genpath: requires a string directory name", "genpath", "nk:genpath:nargin");
    return genpath(root.as_ref(), ctxFsMut(ctx), mr);
}

Value io_pwd(PluginContext *ctx, keel::Allocator *mr) { return pwd(ctxFsMut(ctx), mr); }

void io_cd(const Value &dirVal, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (dirVal.isUnset() && outs.empty()) {
        keel::String c = getActualCwd(ctxFsMut(ctx), mr);
        c.push_back('\n');
        if (ctx) ctx->outputText(c.as_ref());
        return;
    }
    Value res = cd(dirVal, ctxFsMut(ctx), mr);
    if (!outs.empty()) outs[0] = keel::move(res);
}

void io_mkdir(const Value &first, const Value &second, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr) { mkdir(first, second, ctxFsMut(ctx), outs, mr); }
void io_rmdir(const Value &dirVal, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr) { rmdir(dirVal, opts, ctxFsMut(ctx), outs, mr); }

void io_dir(const Value &targetVal, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!outs.empty()) { outs[0] = dir(targetVal, ctxFsMut(ctx), mr); return; }
    FsContext::ResolvedPath rp;
    auto entries = listDirEntries(targetVal, ctxFsMut(ctx), mr, rp);
    keel::String out(mr);
    for (const auto &e : entries) { out.append(e.name); if (e.isDirectory) out.push_back('/'); out.push_back('\n'); }
    if (ctx) ctx->outputText(out.as_ref());
}

void io_ls(const Value &targetVal, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    const keel::String target = targetVal.isUnset() ? keel::String(".", mr) : targetVal.toString();
    auto rp = resolveWithCtx(ctx, target.as_ref());
    if (!rp.fs) throw Error(keel::format("ls: cannot resolve '{}'", target));
    auto entries = rp.fs->listDir(rp.path);
    keel::String out(mr);
    if (outs.empty()) {
        for (const auto &e : entries) { out.append(e.name); out.push_back('\n'); }
        if (ctx) ctx->outputText(out.as_ref());
    } else {
        for (keel::usize i = 0u; i < entries.size(); ++i) { if (i) out.append("  "); out.append(entries[i].name); }
        outs[0] = Value::fromString(out.as_ref(), mr);
    }
}

Value io_isfile(const Value &path, PluginContext *ctx, keel::Allocator *mr) { return isfile(path, ctxFsMut(ctx), mr); }
Value io_isfolder(const Value &path, PluginContext *ctx, keel::Allocator *mr) { return isfolder(path, ctxFsMut(ctx), mr); }
Value io_pathsep(keel::Allocator *mr) { return pathsep(mr); }

} // namespace detail

} // namespace numkit::io
