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

namespace numkit::io {

namespace {

keel::String resolveCsvPath(keel::StringRef rawPath)
{
    keel::String path = keel::String::from(rawPath);
    keel::usize slash = keel::kInvalidIndex;
    for (keel::usize i = path.size(); i > 0u; --i) {
        if (path[i - 1u] == '/' || path[i - 1u] == '\\') {
            slash = i - 1u;
            break;
        }
    }
    const keel::usize fromIdx = (slash == keel::kInvalidIndex) ? 0u : slash + 1u;
    if (path.find('.', fromIdx) == keel::kInvalidIndex)
        path.append(".csv");
    return path;
}

keel::Array<keel::f64> parseCsvLine(keel::Allocator *mr, keel::StringRef raw)
{
    keel::Array<keel::f64> out(mr);
    keel::usize len = raw.size();
    if (len && raw[len - 1u] == '\r')
        --len;

    keel::usize start = 0u;
    for (keel::usize i = 0u; i <= len; ++i) {
        if (i == len || raw[i] == ',') {
            const char *p = raw.data() + start;
            keel::usize n = i - start;
            while (n > 0u && (*p == ' ' || *p == '\t')) { ++p; --n; }
            while (n > 0u && (p[n - 1u] == ' ' || p[n - 1u] == '\t')) --n;
            keel::f64 v = 0.0;
            if (n > 0u) {
                if (auto parsed = keel::parse_f64(keel::StringRef(p, n)); parsed.is_ok())
                    v = parsed.value();
            }
            out.push_back(v);
            start = i + 1u;
        }
    }
    return out;
}

Value csvreadFromStringImpl(keel::StringRef content, keel::usize skipRows, keel::usize skipCols,
                            bool haveRange, keel::usize lastRow, keel::usize lastCol,
                            keel::Allocator *mr)
{
    const keel::usize r1 = skipRows, c1 = skipCols, r2 = lastRow, c2 = lastCol;
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::Array<keel::f64>> rows(scratch.allocator());
    keel::usize lineNo = 0u;
    keel::usize pos = 0u;
    while (pos <= content.size()) {
        const keel::usize nl = content.find('\n', pos);
        const keel::usize end = (nl == keel::kInvalidIndex) ? content.size() : nl;
        if (end == pos && nl == keel::kInvalidIndex)
            break;
        const keel::StringRef line = content.substr(pos, end - pos);
        pos = (nl == keel::kInvalidIndex) ? content.size() + 1u : nl + 1u;

        if (lineNo < r1) {
            ++lineNo;
            continue;
        }
        if (haveRange && lineNo > r2)
            break;
        ++lineNo;

        keel::Array<keel::f64> cells = parseCsvLine(scratch.allocator(), line);
        keel::Array<keel::f64> row(scratch.allocator());
        const keel::usize endCol = haveRange ? keel::min(c2 + 1u, cells.size()) : cells.size();
        if (c1 < endCol)
            row.assign(cells.slice(c1, endCol - c1));
        rows.push_back(keel::move(row));
    }

    keel::usize R, C;
    if (haveRange) {
        R = r2 - r1 + 1u;
        C = c2 - c1 + 1u;
        while (rows.size() < R)
            rows.emplace_back(scratch.allocator());
    } else {
        R = rows.size();
        C = 0u;
        for (auto &r : rows)
            if (r.size() > C) C = r.size();
    }

    if (R == 0u || C == 0u)
        return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);

    auto M = Value::matrix(R, C, ValueType::DOUBLE, mr);
    keel::f64 *data = M.doubleDataMut();
    for (keel::usize r = 0u; r < R; ++r) {
        const auto &row = rows[r];
        const keel::usize n = keel::min(C, row.size());
        for (keel::usize c = 0u; c < n; ++c)
            data[c * R + r] = row[c];
    }
    return M;
}

keel::String slurpFileLocal(const FsContext &fs, keel::StringRef filename, const char *fnName)
{
    FsContext::ResolvedPath resolved{};
    try {
        resolved = fs.resolvePath(filename);
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (!resolved.fs)
        throw Error(keel::format("{}: cannot resolve filesystem for '{}'", fnName, filename),
                    0, 0, fnName, "", keel::format("nk:{}:noFs", fnName));
    try {
        return resolved.fs->readFile(resolved.path.as_ref());
    } catch (const keel::Exception &e) {
        throw Error(keel::format("{}: {}", fnName, e.what()),
                    0, 0, fnName, "", keel::format("nk:{}:readFailed", fnName));
    }
}

void spitFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef content, const char *fnName)
{
    FsContext::ResolvedPath resolved{};
    try {
        resolved = fs.resolvePath(filename);
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (!resolved.fs)
        throw Error(keel::format("{}: cannot resolve filesystem for '{}'", fnName, filename),
                    0, 0, fnName, "", keel::format("nk:{}:noFs", fnName));
    try {
        resolved.fs->writeFile(resolved.path.as_ref(), content);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("{}: {}", fnName, e.what()),
                    0, 0, fnName, "", keel::format("nk:{}:writeFailed", fnName));
    }
}

Value charRow(keel::Allocator *mr, keel::StringRef s)
{
    auto v = Value::matrix(1u, s.size(), ValueType::CHAR, mr);
    for (keel::usize i = 0u; i < s.size(); ++i)
        v.charDataMut()[i] = s[i];
    return v;
}

keel::Array<keel::StringRef> splitLines(keel::StringRef content, keel::Allocator *alloc = nullptr)
{
    keel::Array<keel::StringRef> out(alloc);
    keel::usize pos = 0u;
    while (pos <= content.size()) {
        const keel::usize nl = content.find('\n', pos);
        const keel::usize end = (nl == keel::kInvalidIndex) ? content.size() : nl;
        keel::StringRef line = content.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1u);
        out.push_back(line);
        if (nl == keel::kInvalidIndex)
            break;
        pos = nl + 1u;
    }
    if (!out.empty() && out.back().empty())
        out.pop_back();
    return out;
}

keel::StringRef trimWs(keel::StringRef s)
{
    keel::usize a = 0u, b = s.size();
    while (a < b && keel::is_ascii_space(s[a])) ++a;
    while (b > a && keel::is_ascii_space(s[b - 1u])) --b;
    return s.substr(a, b - a);
}

bool tryParseDouble(keel::StringRef tok, keel::f64 &out)
{
    const keel::StringRef trimmed = trimWs(tok);
    if (trimmed.empty()) {
        out = 0.0;
        return true;
    }
    const auto parsed = keel::parse_f64(trimmed);
    if (!parsed.is_ok())
        return false;
    out = parsed.value();
    return true;
}

keel::Array<keel::StringRef> splitRow(keel::StringRef line, keel::Allocator *alloc = nullptr)
{
    keel::Array<keel::StringRef> tokens(alloc);
    keel::usize start = 0u;
    for (keel::usize i = 0u; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ',' || c == ';' || c == '\t') {
            tokens.push_back(line.substr(start, i - start));
            start = i + 1u;
        }
    }
    tokens.push_back(line.substr(start));
    return tokens;
}

} // namespace

Value csvreadFromString(keel::StringRef content, keel::usize skipRows, keel::usize skipCols,
                        keel::Allocator *mr)
{
    return csvreadFromStringImpl(content, skipRows, skipCols, false, 0u, 0u, mr);
}

Value csvreadFromString(keel::StringRef content, keel::Allocator *mr)
{
    return csvreadFromStringImpl(content, 0u, 0u, false, 0u, 0u, mr);
}

keel::String csvwriteToString(const Value &M, keel::usize offR, keel::usize offC, keel::Allocator *mr)
{
    const keel::usize R = M.dims().rows();
    const keel::usize C = M.dims().cols();

    keel::String out(mr);
    for (keel::usize r = 0u; r < offR; ++r)
        out.push_back('\n');

    auto writeCell = [&](keel::f64 v) {
        char buf[64];
        out.append(keel::format_f64_general_to(v, 15, buf));
    };

    for (keel::usize r = 0u; r < R; ++r) {
        for (keel::usize c = 0u; c < offC; ++c)
            out.push_back(',');
        for (keel::usize c = 0u; c < C; ++c) {
            if (c > 0u)
                out.push_back(',');
            keel::f64 v = 0.0;
            if (M.type() == ValueType::DOUBLE) {
                v = M.isScalar() ? M.toScalar() : M(r, c);
            } else if (M.isLogical()) {
                if (M.isScalar())
                    v = M.toBool() ? 1.0 : 0.0;
                else
                    v = M.logicalData()[M.dims().sub2ind(r, c)] ? 1.0 : 0.0;
            } else if (M.isComplex()) {
                v = M.isScalar() ? M.toComplex().real() : M.complexElem(r, c).real();
            } else if (M.isNumeric()) {
                v = M.isScalar() ? M.toScalar() : M(r, c);
            }
            writeCell(v);
        }
        out.push_back('\n');
    }
    return out;
}

Value readmatrixFromString(keel::StringRef content, keel::Allocator *mr)
{
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    auto lines = splitLines(content, scratch.allocator());

    keel::usize skip = 0u;
    for (; skip < lines.size(); ++skip) {
        if (trimWs(lines[skip]).empty()) continue;
        auto toks = splitRow(lines[skip], scratch.allocator());
        bool anyNum = false;
        for (keel::StringRef t : toks) {
            keel::f64 dummy = 0.0;
            if (tryParseDouble(trimWs(t), dummy)) {
                anyNum = true;
                break;
            }
        }
        if (anyNum) break;
    }

    keel::Array<keel::Array<keel::f64>> rows(scratch.allocator());
    keel::usize maxCols = 0u;
    for (keel::usize i = skip; i < lines.size(); ++i) {
        if (trimWs(lines[i]).empty()) continue;
        auto toks = splitRow(lines[i], scratch.allocator());
        keel::Array<keel::f64> row(scratch.allocator());
        row.reserve(toks.size());
        for (keel::StringRef t : toks) {
            keel::f64 v = 0.0;
            tryParseDouble(trimWs(t), v);
            row.push_back(v);
        }
        if (row.size() > maxCols) maxCols = row.size();
        rows.push_back(keel::move(row));
    }

    const keel::usize R = rows.size();
    auto out = Value::matrix(R, maxCols, ValueType::DOUBLE, mr);
    keel::f64 *dst = out.doubleDataMut();
    for (keel::usize r = 0u; r < R; ++r) {
        for (keel::usize c = 0u; c < maxCols; ++c) {
            const keel::f64 v = (c < rows[r].size()) ? rows[r][c] : 0.0;
            dst[c * R + r] = v;
        }
    }
    return out;
}

keel::String writematrixToString(const Value &m, keel::Allocator *mr)
{
    if (m.isComplex())
        throw Error("writematrix: complex matrices are not supported",
                    0, 0, "writematrix", "", "nk:writematrix:complex");
    const auto &d = m.dims();
    if (d.is3D())
        throw Error("writematrix: 3-D arrays are not supported",
                    0, 0, "writematrix", "", "nk:writematrix:nd");
    const keel::usize R = d.rows(), C = d.cols();

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    const keel::ArrayRef<keel::f64> vals = m.viewDouble(scratch);
    keel::String out(mr);
    for (keel::usize r = 0u; r < R; ++r) {
        for (keel::usize c = 0u; c < C; ++c) {
            if (c) out.push_back(',');
            const keel::f64 v = vals[c * R + r];
            if (keel::is_finite(v) && keel::floor(v) == v && keel::abs(v) < 1e16) {
                keel::format_into(out, "{}", keel::as<keel::i64>(v));
            } else {
                char buf[64];
                out.append(keel::format_f64_general_to(v, 15, buf));
            }
        }
        out.push_back('\n');
    }
    return out;
}

Value csvread(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 4u, "csvread");
    if (!filename.isText())
        throw Error("csvread requires a filename as the first argument");

    const keel::String fname = resolveCsvPath(filename.toString().as_ref());

    keel::usize r1 = 0u, c1 = 0u, r2 = 0u, c2 = 0u;
    bool haveRange = false;

    if (!opts.empty())
        r1 = keel::as<keel::usize>(opts[0].toScalar());
    if (opts.size() >= 2u)
        c1 = keel::as<keel::usize>(opts[1].toScalar());
    if (opts.size() >= 3u) {
        if (opts[2].numel() != 4u)
            throw Error("csvread: range argument must be [R1 C1 R2 C2]");
        haveRange = true;
        r2 = keel::as<keel::usize>(opts[2](2u));
        c2 = keel::as<keel::usize>(opts[2](3u));
        if (r2 < r1 || c2 < c1)
            throw Error("csvread: invalid range [R1 C1 R2 C2]");
    }

    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), fname.as_ref(), "csvread");
    return csvreadFromStringImpl(content.as_ref(), r1, c1, haveRange, r2, c2, mr);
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
        offR = keel::as<keel::usize>(opts[0].toScalar());
    if (opts.size() >= 2u)
        offC = keel::as<keel::usize>(opts[1].toScalar());

    const keel::String out = csvwriteToString(M, offR, offC, mr);
    spitFileLocal(detail::effectiveFs(fs), fname.as_ref(), out.as_ref(), "csvwrite");
}

Value dlmread(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    if (!filename.isText())
        throw Error("dlmread: first argument must be a filename",
                    0, 0, "dlmread", "", "nk:dlmread:badFilename");

    const keel::String fname = filename.toString();
    keel::String delim;
    bool hasDelim = false;
    keel::usize argIdx = 0u;
    if (argIdx < opts.size() && opts[argIdx].isText()) {
        delim = opts[argIdx].toString();
        hasDelim = !delim.empty();
        ++argIdx;
    }

    keel::usize r1 = 0u, c1 = 0u, r2 = 0u, c2 = 0u;
    bool haveRange = false;
    if (argIdx < opts.size()) {
        if (opts[argIdx].numel() == 4u) {
            keel::f64 rng[4]{};
            opts[argIdx].copyAsDouble(rng);
            r1 = keel::as<keel::usize>(rng[0]);
            c1 = keel::as<keel::usize>(rng[1]);
            r2 = keel::as<keel::usize>(rng[2]);
            c2 = keel::as<keel::usize>(rng[3]);
            haveRange = true;
            if (r2 < r1 || c2 < c1)
                throw Error("dlmread: invalid range [R1 C1 R2 C2]",
                            0, 0, "dlmread", "", "nk:dlmread:badRange");
        } else {
            r1 = keel::as<keel::usize>(opts[argIdx].toScalar());
            if (argIdx + 1u < opts.size())
                c1 = keel::as<keel::usize>(opts[argIdx + 1u].toScalar());
            if (argIdx + 2u < opts.size()) {
                if (opts[argIdx + 2u].numel() != 4u)
                    throw Error("dlmread: range argument must be [R1 C1 R2 C2]",
                                0, 0, "dlmread", "", "nk:dlmread:badRange");
                keel::f64 rng[4]{};
                opts[argIdx + 2u].copyAsDouble(rng);
                haveRange = true;
                r2 = keel::as<keel::usize>(rng[2]);
                c2 = keel::as<keel::usize>(rng[3]);
                if (r2 < r1 || c2 < c1)
                    throw Error("dlmread: invalid range [R1 C1 R2 C2]",
                                0, 0, "dlmread", "", "nk:dlmread:badRange");
            }
        }
    }

    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), fname.as_ref(), "dlmread");

    char sep = '\0';
    if (hasDelim) {
        if (delim == "\\t") sep = '\t';
        else sep = delim[0];
        if (sep == ' ') sep = '\0';
    } else {
        keel::usize p = 0u;
        while (p < content.size()) {
            keel::usize nl = content.find('\n', p);
            if (nl == keel::kInvalidIndex) nl = content.size();
            keel::StringRef ln(content.data() + p, nl - p);
            while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ' || ln.back() == '\t'))
                ln = ln.substr(0u, ln.size() - 1u);
            if (!ln.empty()) {
                if (ln.find(',') != keel::kInvalidIndex) sep = ',';
                else if (ln.find(';') != keel::kInvalidIndex) sep = ';';
                else if (ln.find('\t') != keel::kInvalidIndex) sep = '\t';
                else sep = '\0';
                break;
            }
            p = (nl < content.size()) ? nl + 1u : content.size();
        }
    }

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::Array<keel::f64>> rows(scratch.allocator());
    keel::usize lineNo = 0u;
    keel::usize pos = 0u;
    while (pos < content.size()) {
        keel::usize nl = content.find('\n', pos);
        if (nl == keel::kInvalidIndex) nl = content.size();
        keel::StringRef raw(content.data() + pos, nl - pos);
        pos = (nl < content.size()) ? nl + 1u : content.size();

        if (!raw.empty() && raw.back() == '\r')
            raw = raw.substr(0u, raw.size() - 1u);
        keel::usize trimmedStart = 0u;
        while (trimmedStart < raw.size() && (raw[trimmedStart] == ' ' || raw[trimmedStart] == '\t'))
            ++trimmedStart;
        if (trimmedStart == raw.size()) {
            ++lineNo;
            continue;
        }
        if (lineNo < r1) {
            ++lineNo;
            continue;
        }
        if (haveRange && lineNo > r2)
            break;

        keel::Array<keel::f64> parsed(scratch.allocator());
        if (sep == '\0') {
            keel::usize i = trimmedStart;
            while (i < raw.size()) {
                while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
                if (i >= raw.size()) break;
                keel::usize j = i;
                while (j < raw.size() && raw[j] != ' ' && raw[j] != '\t') ++j;
                keel::f64 v = 0.0;
                if (auto res = keel::parse_f64(raw.substr(i, j - i)); res.is_ok())
                    v = res.value();
                parsed.push_back(v);
                i = j;
            }
        } else {
            keel::usize start = 0u;
            for (keel::usize i = 0u; i <= raw.size(); ++i) {
                if (i == raw.size() || raw[i] == sep) {
                    const char *p = raw.data() + start;
                    keel::usize n = i - start;
                    while (n > 0u && (*p == ' ' || *p == '\t')) { ++p; --n; }
                    while (n > 0u && (p[n - 1u] == ' ' || p[n - 1u] == '\t')) --n;
                    keel::f64 v = 0.0;
                    if (n > 0u) {
                        if (auto res = keel::parse_f64(keel::StringRef(p, n)); res.is_ok())
                            v = res.value();
                    }
                    parsed.push_back(v);
                    start = i + 1u;
                }
            }
        }

        keel::Array<keel::f64> sliced(scratch.allocator());
        const keel::usize colEnd = haveRange ? keel::min(parsed.size(), c2 + 1u) : parsed.size();
        for (keel::usize col = c1; col < colEnd; ++col)
            sliced.push_back(parsed[col]);
        rows.push_back(keel::move(sliced));
        ++lineNo;
    }

    if (rows.empty())
        return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);
    keel::usize maxCols = 0u;
    for (const auto &r : rows)
        if (r.size() > maxCols) maxCols = r.size();
    Value out = Value::matrix(rows.size(), maxCols, ValueType::DOUBLE, mr);
    keel::f64 *dst = out.doubleDataMut();
    for (keel::usize r = 0u; r < rows.size(); ++r)
        for (keel::usize c = 0u; c < maxCols; ++c)
            dst[c * rows.size() + r] = (c < rows[r].size()) ? rows[r][c] : 0.0;
    return out;
}

void dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
              FsContext *fs, keel::Allocator *mr)
{
    (void)opts;
    csvwrite(filename, M, {}, fs, mr);
}

Value fileread(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), filename, "fileread");
    return charRow(mr, content.as_ref());
}

Value readlines(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), filename, "readlines");
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    auto lines = splitLines(content.as_ref(), scratch.allocator());
    auto out = Value::stringArray(lines.size(), 1u, mr);
    for (keel::usize i = 0u; i < lines.size(); ++i)
        out.stringElemSet(i, lines[i]);
    return out;
}

void writelines(const Value &lines, keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    keel::String out(mr);
    auto append = [&](keel::StringRef s) {
        out.append(s);
        out.append(keel::fs_line_ending());
    };

    if (lines.type() == ValueType::STRING && lines.numel() != 1u) {
        const keel::usize n = lines.numel();
        for (keel::usize i = 0u; i < n; ++i)
            append(lines.stringElemRef(i));
    } else if (lines.isText()) {
        append(lines.asStringRef());
    } else if (lines.isCell()) {
        const keel::usize n = lines.numel();
        for (keel::usize i = 0u; i < n; ++i) {
            const Value &cell = lines.cellAt(i);
            if (!cell.isText())
                throw Error("writelines: each cell element must be a string",
                            0, 0, "writelines", "", "nk:writelines:badCell");
            append(cell.toString().as_ref());
        }
    } else {
        throw Error("writelines: lines must be a string, string array, or cell of strings",
                    0, 0, "writelines", "", "nk:writelines:badArg");
    }
    spitFileLocal(detail::effectiveFs(fs), filename, out.as_ref(), "writelines");
}

Value readmatrix(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), filename, "readmatrix");
    return readmatrixFromString(content.as_ref(), mr);
}

void writematrix(const Value &m, keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    const keel::String content = writematrixToString(m, mr);
    spitFileLocal(detail::effectiveFs(fs), filename, content.as_ref(), "writematrix");
}

void type(keel::StringRef filename, keel::FunctionRef<void(keel::StringRef)> out,
          FsContext *fs, keel::Allocator *)
{
    const keel::String content = slurpFileLocal(detail::effectiveFs(fs), filename, "type");
    out(content.as_ref());
    if (content.empty() || content.back() != '\n')
        out("\n");
}

namespace detail {

namespace {

Value resolveReadPathVal(PluginContext *ctx, const Value &fnameVal, keel::Allocator *mr)
{
    if (!ctx || !fnameVal.isText())
        return fnameVal;
    const keel::String fname = fnameVal.toString();
    try {
        if (const FsContext *fsc = ctx->fsContextPtr()) {
            auto direct = fsc->resolvePath(fname.as_ref());
            if (direct.fs && direct.fs->exists(direct.path.as_ref()))
                return fnameVal;
        }
        auto rp = ctx->resolvePath(fname.as_ref());
        if (rp.fs && rp.fs->exists(rp.path.as_ref()))
            return Value::fromString(rp.path.as_ref(), mr);
    } catch (...) {
    }
    return fnameVal;
}

} // namespace

Value io_csvread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const Value resolved = resolveReadPathVal(ctx, filename, mr);
    return csvread(resolved, opts, ctxFsMut(ctx), mr);
}

void io_csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
                 PluginContext *ctx, keel::Allocator *mr)
{
    csvwrite(filename, M, opts, ctxFsMut(ctx), mr);
}

Value io_dlmread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const Value resolved = resolveReadPathVal(ctx, filename, mr);
    return dlmread(resolved, opts, ctxFsMut(ctx), mr);
}

void io_dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts,
                 PluginContext *ctx, keel::Allocator *mr)
{
    dlmwrite(filename, M, opts, ctxFsMut(ctx), mr);
}

Value io_fileread(const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "fileread: requires a filename string", "fileread", "nk:fileread:nargin");
    return fileread(fname.as_ref(), ctxFsMut(ctx), mr);
}

Value io_readlines(const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "readlines: requires a filename string", "readlines", "nk:readlines:nargin");
    return readlines(fname.as_ref(), ctxFsMut(ctx), mr);
}

void io_writelines(const Value &lines, const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "writelines: filename must be a string", "writelines", "nk:writelines:badFilename");
    writelines(lines, fname.as_ref(), ctxFsMut(ctx), mr);
}

Value io_readmatrix(const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "readmatrix: requires a filename string", "readmatrix", "nk:readmatrix:nargin");
    return readmatrix(fname.as_ref(), ctxFsMut(ctx), mr);
}

void io_writematrix(const Value &m, const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "writematrix: filename must be a string", "writematrix", "nk:writematrix:badFilename");
    writematrix(m, fname.as_ref(), ctxFsMut(ctx), mr);
}

void io_type(const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(
        filename, "type: requires a filename string", "type", "nk:type:nargin");
    auto sink = [ctx](keel::StringRef s) {
        if (ctx) ctx->outputText(s);
    };
    type(fname.as_ref(), sink, ctxFsMut(ctx), mr);
}

} // namespace detail

} // namespace numkit::io
