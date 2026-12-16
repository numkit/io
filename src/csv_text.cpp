// src/csv_text.cpp
//
// CSV / delimited text & modern text file I/O:
// csvreadFromString, csvwriteToString, readmatrixFromString, writematrixToString,
// csvread, csvwrite, dlmread, dlmwrite, fileread, readlines, writelines,
// readmatrix, writematrix, type.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/csv.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/subscripts.hpp>
#include <numkit/value/text_format.hpp>
#include <numkit/value/subscripts.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace detail {

keel::String slurpFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef fnName)
{
    FsContext::ResolvedPath resolved{};
    try {
        resolved = fs.resolvePath(filename);
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (!resolved.fs) {
        throw Error(keel::format("{}: cannot resolve filesystem for '{}'", fnName, filename),
                    0, 0, fnName, "", keel::format("nk:{}:noFs", fnName));
    }
    try {
        return resolved.fs->readFile(resolved.path.as_ref());
    } catch (const keel::Exception &e) {
        throw Error(keel::format("{}: {}", fnName, e.what()),
                    0, 0, fnName, "", keel::format("nk:{}:readFailed", fnName));
    }
}

void spitFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef content,
                   keel::StringRef fnName, bool appendMode)
{
    FsContext::ResolvedPath resolved{};
    try {
        resolved = fs.resolvePath(filename);
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (!resolved.fs) {
        throw Error(keel::format("{}: cannot resolve filesystem for '{}'", fnName, filename),
                    0, 0, fnName, "", keel::format("nk:{}:noFs", fnName));
    }
    try {
        if (appendMode && resolved.fs->exists(resolved.path.as_ref())) {
            keel::String combined = resolved.fs->readFile(resolved.path.as_ref());
            combined.append(content);
            resolved.fs->writeFile(resolved.path.as_ref(), combined.as_ref());
        } else {
            resolved.fs->writeFile(resolved.path.as_ref(), content);
        }
    } catch (const keel::Exception &e) {
        throw Error(keel::format("{}: {}", fnName, e.what()),
                    0, 0, fnName, "", keel::format("nk:{}:writeFailed", fnName));
    }
}

Value readMatrixCsvValue(keel::StringRef content, const keel::csv::MatrixReadOptions &opts,
                         keel::StringRef fnName, keel::Allocator *mr)
{
    auto res = keel::csv::read_matrix(content, opts, mr);
    if (!res.is_ok()) {
        throw Error(keel::format("{}: {}", fnName, res.error().message),
                    0, 0, fnName, "", keel::format("nk:{}:readMatrixFailed", fnName));
    }
    const auto &mat = res.value();
    if (mat.rows == 0u || mat.cols == 0u)
        return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);
    auto M = Value::matrix(mat.rows, mat.cols, ValueType::DOUBLE, mr);
    keel::mem_copy(M.dataMut<keel::f64>(), mat.data.data(), mat.data.size() * sizeof(keel::f64));
    return M;
}

} // namespace detail

namespace {

Value readMatrixValue(keel::StringRef content, const keel::csv::MatrixReadOptions &opts,
                      keel::StringRef fnName, keel::Allocator *mr)
{
    return detail::readMatrixCsvValue(content, opts, fnName, mr);
}

keel::String slurpFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef fnName)
{
    return detail::slurpFileLocal(fs, filename, fnName);
}

void spitFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef content,
                   keel::StringRef fnName, bool appendMode = false)
{
    detail::spitFileLocal(fs, filename, content, fnName, appendMode);
}

keel::String resolveCsvPath(keel::StringRef rawPath)
{
    keel::String path = keel::String::from(rawPath);
    const keel::usize slash = detail::lastSepPos(path.as_ref());
    const keel::usize fromIdx = (slash == keel::kInvalidIndex) ? 0u : slash + 1u;
    if (path.find('.', fromIdx) == keel::kInvalidIndex)
        path.append(".csv");
    return path;
}

keel::ArrayRef<keel::f64> extractMatrixDoubles(const Value &M, keel::ArenaTemp &scratch,
                                               keel::Array<keel::f64> &buf,
                                               keel::usize &rows, keel::usize &cols)
{
    rows = M.dims().rows();
    cols = M.dims().cols();
    if (M.isComplex()) {
        buf.resize_uninit(rows * cols);
        for (keel::usize c = 0u; c < cols; ++c) {
            for (keel::usize r = 0u; r < rows; ++r) {
                buf[c * rows + r] = M.isScalar() ? coerce::toComplex(M).real() : complexElem(M, r, c).real();
            }
        }
        return buf.as_ref();
    }
    if (M.isNumeric() || M.isLogical())
        return coerce::viewDouble(M, scratch);
    buf.resize(rows * cols, 0.0);
    return buf.as_ref();
}

keel::String normalizeDelimString(keel::StringRef raw, keel::Allocator *alloc)
{
    if (raw == "\\t")
        return keel::String::from("\t", alloc);
    if (raw.empty())
        return keel::String::from(",", alloc);
    return keel::String::from(raw, alloc);
}

bool isDlmwriteKeywordOrFlag(keel::StringRef s) noexcept
{
    return s.equals_ignore_ascii_case("-append")
        || s.equals_ignore_ascii_case("delimiter")
        || s.equals_ignore_ascii_case("roffset")
        || s.equals_ignore_ascii_case("coffset")
        || s.equals_ignore_ascii_case("precision")
        || s.equals_ignore_ascii_case("newline");
}

keel::String formatMatrixWithCustomFmt(keel::ArrayRef<keel::f64> data, keel::usize rows, keel::usize cols,
                                       keel::StringRef delim, keel::StringRef newline,
                                       keel::usize rowOffset, keel::usize colOffset,
                                       keel::StringRef fmt, keel::Allocator *mr)
{
    keel::String out(mr);
    for (keel::usize r = 0u; r < rowOffset; ++r)
        out.append(newline);
    for (keel::usize r = 0u; r < rows; ++r) {
        for (keel::usize c = 0u; c < colOffset; ++c)
            out.append(delim);
        for (keel::usize c = 0u; c < cols; ++c) {
            if (c > 0u)
                out.append(delim);
            const Value arg = Value::scalar(data[c * rows + r]);
            out.append(formatOnce(fmt, keel::ArrayRef<Value>(&arg, 1u), 0u, true).as_ref());
        }
        out.append(newline);
    }
    return out;
}

} // namespace

Value csvreadFromString(keel::StringRef content, keel::usize skipRows, keel::usize skipCols,
                        keel::Allocator *mr)
{
    keel::csv::MatrixReadOptions opts;
    opts.delimiter = ',';
    opts.skip_blank_lines = false;
    opts.skip_rows = skipRows;
    opts.skip_cols = skipCols;
    opts.layout = keel::csv::Layout::ColMajor;
    return readMatrixValue(content, opts, "csvread", mr);
}

Value csvreadFromString(keel::StringRef content, keel::Allocator *mr)
{
    return csvreadFromString(content, 0u, 0u, mr);
}

keel::String csvwriteToString(const Value &M, keel::usize offR, keel::usize offC, keel::Allocator *mr)
{
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::f64> tmpBuf(scratch.allocator());
    keel::usize R = 0u, C = 0u;
    const keel::ArrayRef<keel::f64> vals = extractMatrixDoubles(M, scratch, tmpBuf, R, C);

    keel::csv::MatrixWriteOptions wopts;
    wopts.delimiter = ",";
    wopts.newline = "\n";
    wopts.row_offset = offR;
    wopts.col_offset = offC;
    wopts.precision = 15;
    wopts.clean_integers = false;
    wopts.layout = keel::csv::Layout::ColMajor;
    return keel::csv::write_matrix(vals, R, C, wopts, mr);
}

Value readmatrixFromString(keel::StringRef content, keel::Allocator *mr)
{
    keel::csv::MatrixReadOptions opts;
    opts.multi_delimiter = true;
    opts.skip_header_rows = true;
    opts.skip_blank_lines = true;
    opts.layout = keel::csv::Layout::ColMajor;
    return readMatrixValue(content, opts, "readmatrix", mr);
}

keel::String writematrixToString(const Value &m, keel::Allocator *mr)
{
    if (m.isComplex()) {
        throw Error("writematrix: complex matrices are not supported",
                    0, 0, "writematrix", "", "nk:writematrix:complex");
    }
    const auto &d = m.dims();
    if (d.is3D()) {
        throw Error("writematrix: 3-D arrays are not supported",
                    0, 0, "writematrix", "", "nk:writematrix:nd");
    }
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    const keel::ArrayRef<keel::f64> vals = coerce::viewDouble(m, scratch);

    keel::csv::MatrixWriteOptions wopts;
    wopts.delimiter = ",";
    wopts.newline = "\n";
    wopts.precision = 15;
    wopts.clean_integers = true;
    wopts.layout = keel::csv::Layout::ColMajor;
    return keel::csv::write_matrix(vals, d.rows(), d.cols(), wopts, mr);
}

Value csvread(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 4u, "csvread");
    if (!filename.isText())
        throw Error("csvread requires a filename as the first argument");

    const keel::String fname = resolveCsvPath(filename.toString().as_ref());
    keel::csv::MatrixReadOptions ropts;
    ropts.delimiter = ',';
    ropts.skip_blank_lines = false;
    ropts.layout = keel::csv::Layout::ColMajor;

    if (!opts.empty())
        ropts.skip_rows = argcheck::floorLength(opts[0], 2, "R", "csvread");
    if (opts.size() >= 2u)
        ropts.skip_cols = argcheck::floorLength(opts[1], 3, "C", "csvread");
    if (opts.size() >= 3u) {
        if (opts[2].numel() != 4u)
            throw Error("csvread: range argument must be [R1 C1 R2 C2]");
        ropts.has_range = true;
        ropts.last_row = keel::as<keel::usize>(doubleElem(opts[2], 2u));
        ropts.last_col = keel::as<keel::usize>(doubleElem(opts[2], 3u));
        if (ropts.last_row < ropts.skip_rows || ropts.last_col < ropts.skip_cols)
            throw Error("csvread: invalid range [R1 C1 R2 C2]");
    }

    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), fname.as_ref(), "csvread");
    return readMatrixValue(content.as_ref(), ropts, "csvread", mr);
}

void csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
              FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(2u + opts.size(), 2u, 4u, "csvwrite");
    if (!filename.isText())
        throw Error("csvwrite: first argument must be a filename");

    const keel::String fname = resolveCsvPath(filename.toString().as_ref());
    keel::usize offR = 0u, offC = 0u;
    if (!opts.empty())
        offR = argcheck::floorLength(opts[0], 3, "R", "csvwrite");
    if (opts.size() >= 2u)
        offC = argcheck::floorLength(opts[1], 4, "C", "csvwrite");

    const keel::String out = csvwriteToString(M, offR, offC, mr);
    spitFileLocal(detail::effectiveFs(fs), fname.as_ref(), out.as_ref(), "csvwrite");
}

Value dlmread(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 5u, "dlmread");
    if (!filename.isText()) {
        throw Error("dlmread: first argument must be a filename",
                    0, 0, "dlmread", "", "nk:dlmread:badFilename");
    }

    const keel::String fname = filename.toString();
    keel::csv::MatrixReadOptions ropts;
    ropts.skip_blank_lines = true;
    ropts.layout = keel::csv::Layout::ColMajor;

    keel::usize argIdx = 0u;
    if (argIdx < opts.size() && opts[argIdx].isText()) {
        const keel::String delim = opts[argIdx].toString();
        if (!delim.empty()) {
            char sep = (delim == "\\t") ? '\t' : delim[0];
            if (sep == ' ') sep = '\0';
            ropts.delimiter = sep;
            ropts.auto_detect_delimiter = false;
        } else {
            ropts.auto_detect_delimiter = true;
        }
        ++argIdx;
    } else {
        ropts.auto_detect_delimiter = true;
    }

    if (argIdx < opts.size()) {
        if (opts[argIdx].numel() == 4u) {
            keel::f64 rng[4]{};
            coerce::copyAsDouble(opts[argIdx], rng);
            ropts.skip_rows = keel::as<keel::usize>(rng[0]);
            ropts.skip_cols = keel::as<keel::usize>(rng[1]);
            ropts.last_row = keel::as<keel::usize>(rng[2]);
            ropts.last_col = keel::as<keel::usize>(rng[3]);
            ropts.has_range = true;
            if (ropts.last_row < ropts.skip_rows || ropts.last_col < ropts.skip_cols) {
                throw Error("dlmread: invalid range [R1 C1 R2 C2]",
                            0, 0, "dlmread", "", "nk:dlmread:badRange");
            }
        } else {
            ropts.skip_rows = argcheck::floorLength(opts[argIdx], keel::as<keel::i32>(argIdx + 2u), "R", "dlmread");
            if (argIdx + 1u < opts.size())
                ropts.skip_cols = argcheck::floorLength(opts[argIdx + 1u], keel::as<keel::i32>(argIdx + 3u), "C", "dlmread");
            if (argIdx + 2u < opts.size()) {
                if (opts[argIdx + 2u].numel() != 4u) {
                    throw Error("dlmread: range argument must be [R1 C1 R2 C2]",
                                0, 0, "dlmread", "", "nk:dlmread:badRange");
                }
                keel::f64 rng[4]{};
                coerce::copyAsDouble(opts[argIdx + 2u], rng);
                ropts.has_range = true;
                ropts.last_row = keel::as<keel::usize>(rng[2]);
                ropts.last_col = keel::as<keel::usize>(rng[3]);
                if (ropts.last_row < ropts.skip_rows || ropts.last_col < ropts.skip_cols) {
                    throw Error("dlmread: invalid range [R1 C1 R2 C2]",
                                0, 0, "dlmread", "", "nk:dlmread:badRange");
                }
            }
        }
    }

    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), fname.as_ref(), "dlmread");
    return readMatrixValue(content.as_ref(), ropts, "dlmread", mr);
}

void dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
              FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(2u + opts.size(), 2u, "dlmwrite");
    if (!filename.isText()) {
        throw Error("dlmwrite: first argument must be a filename",
                    0, 0, "dlmwrite", "", "nk:dlmwrite:badFilename");
    }

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::String delim = keel::String::from(",", scratch.allocator());
    keel::String newline = keel::String::from("\n", scratch.allocator());
    keel::usize rowOffset = 0u;
    keel::usize colOffset = 0u;
    keel::i32 precision = 15;
    keel::String customFmt(scratch.allocator());
    bool appendMode = false;

    keel::usize idx = 0u;
    if (!opts.empty()) {
        const Value &first = opts[0];
        if (!first.isText()) {
            throw Error("dlmwrite: option or delimiter must be text",
                        0, 0, "dlmwrite", "", "nk:dlmwrite:badOption");
        }
        const keel::String s0 = first.toString();
        if (opts.size() == 1u && !s0.equals_ignore_ascii_case("-append")) {
            delim = normalizeDelimString(s0.as_ref(), scratch.allocator());
            idx = 1u;
        } else if (opts.size() >= 3u && !isDlmwriteKeywordOrFlag(s0.as_ref())
                   && opts[1].isScalar() && !opts[1].isText()
                   && opts[2].isScalar() && !opts[2].isText()) {
            delim = normalizeDelimString(s0.as_ref(), scratch.allocator());
            rowOffset = argcheck::floorLength(opts[1], 4, "R", "dlmwrite");
            colOffset = argcheck::floorLength(opts[2], 5, "C", "dlmwrite");
            idx = 3u;
        }
    }

    argcheck::ArgParser parser(opts.slice(idx), "dlmwrite", 3u + idx);
    parser.allowPrefix(false).unknownTag("nk:dlmwrite:badOption");
    parser.parse(
        argcheck::optFlag(appendMode, "-append"),
        argcheck::optCustom("delimiter", [&](const Value &val) {
            if (!val.isText())
                throw Error("dlmwrite: 'delimiter' must be a text string");
            delim = normalizeDelimString(val.toString().as_ref(), scratch.allocator());
        }),
        argcheck::optCustom("roffset", [&](const Value &val, keel::i32 valPos) {
            rowOffset = argcheck::floorLength(val, valPos, "roffset", "dlmwrite");
        }),
        argcheck::optCustom("coffset", [&](const Value &val, keel::i32 valPos) {
            colOffset = argcheck::floorLength(val, valPos, "coffset", "dlmwrite");
        }),
        argcheck::optCustom("precision", [&](const Value &val, keel::i32 valPos) {
            if (val.isText()) {
                customFmt = val.toString();
            } else {
                const keel::f64 p = argcheck::expectedReal(val, valPos, "precision", "dlmwrite");
                precision = argcheck::expectedPositiveInteger(p, valPos, "precision", "dlmwrite");
                customFmt.clear();
            }
        }),
        argcheck::optCustom("newline", [&](const Value &val) {
            if (!val.isText())
                throw Error("dlmwrite: 'newline' must be 'pc' or 'unix'");
            const keel::String nl = val.toString();
            if (nl.equals_ignore_ascii_case("pc"))
                newline.assign("\r\n");
            else if (nl.equals_ignore_ascii_case("unix"))
                newline.assign("\n");
            else
                throw Error("dlmwrite: 'newline' must be 'pc' or 'unix'");
        })
    );

    keel::Array<keel::f64> tmpBuf(scratch.allocator());
    keel::usize R = 0u, C = 0u;
    const keel::ArrayRef<keel::f64> vals = extractMatrixDoubles(M, scratch, tmpBuf, R, C);

    keel::String out(scratch.allocator());
    if (!customFmt.empty()) {
        out = formatMatrixWithCustomFmt(vals, R, C, delim.as_ref(), newline.as_ref(),
                                        rowOffset, colOffset, customFmt.as_ref(), scratch.allocator());
    } else {
        keel::csv::MatrixWriteOptions wopts;
        wopts.delimiter = delim.as_ref();
        wopts.newline = newline.as_ref();
        wopts.row_offset = rowOffset;
        wopts.col_offset = colOffset;
        wopts.precision = precision;
        wopts.clean_integers = false;
        wopts.layout = keel::csv::Layout::ColMajor;
        out = keel::csv::write_matrix(vals, R, C, wopts, scratch.allocator());
    }

    const keel::String fname = filename.toString();
    spitFileLocal(detail::effectiveFs(fs), fname.as_ref(), out.as_ref(), "dlmwrite", appendMode);
}

namespace detail {

Value io_csvread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    return csvread(resolveReadPathVal(ctx, filename, mr), opts, ctxFsMut(ctx), mr);
}

void io_csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
                 PluginContext *ctx, keel::Allocator *mr)
{
    csvwrite(filename, M, opts, ctxFsMut(ctx), mr);
}

Value io_dlmread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    return dlmread(resolveReadPathVal(ctx, filename, mr), opts, ctxFsMut(ctx), mr);
}

void io_dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
                 PluginContext *ctx, keel::Allocator *mr)
{
    dlmwrite(filename, M, opts, ctxFsMut(ctx), mr);
}

} // namespace detail

} // namespace numkit::io
