// src/textscan.cpp
//
// Formatted columnar scanning: textscan and textread.

#include "io_internal.hpp"

#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace {

struct TextscanOptions {
    explicit TextscanOptions(keel::Allocator *mr)
        : delimiters(mr)
        , endOfLine(keel::String::from("\r\n", mr))
        , commentStyle(mr)
        , treatAsEmpty(mr)
    {}

    keel::String delimiters;
    keel::String endOfLine;
    keel::usize headerLines = 0u;
    keel::String commentStyle;
    keel::Array<keel::String> treatAsEmpty;
    bool multipleDelimsAsOne = false;
    bool collectOutput = false;
    keel::f64 emptyValue = keel::Limits<keel::f64>::quiet_nan();
};

struct TextscanConv {
    char spec;
    bool suppress;
    keel::i32 width;
};

struct StagedNum {
    keel::usize col;
    keel::f64 val;
};

struct StagedStr {
    keel::usize col;
    keel::String val;
};

keel::Array<TextscanConv> parseTextscanFormat(keel::StringRef fmt, keel::Allocator *mr)
{
    keel::Array<TextscanConv> out(mr);
    for (keel::usize i = 0u; i < fmt.size(); ++i) {
        if (fmt[i] != '%')
            continue;
        ++i;
        bool suppress = false;
        if (i < fmt.size() && fmt[i] == '*') {
            suppress = true;
            ++i;
        }
        keel::i32 width = -1;
        while (i < fmt.size() && keel::is_ascii_digit(fmt[i])) {
            if (width < 0) width = 0;
            width = width * 10 + (fmt[i] - '0');
            ++i;
        }
        if (i >= fmt.size())
            throw Error("textscan: truncated format specifier");
        const char spec = fmt[i];
        switch (spec) {
        case 'd': case 'i': case 'u':
        case 'f': case 'e': case 'g': case 'E': case 'G':
        case 'x': case 'X': case 'o':
        case 's':
            break;
        default:
            throw Error(keel::format("textscan: unsupported conversion '%{}'", spec));
        }
        out.push_back({spec, suppress, width});
    }
    if (out.empty())
        throw Error("textscan: format must contain at least one conversion");
    return out;
}

enum class ColKind : keel::u8 { Double, Int32, Uint32, CellStr };

ColKind colKindForSpec(char sp) noexcept
{
    if (sp == 's') return ColKind::CellStr;
    if (sp == 'd' || sp == 'i') return ColKind::Int32;
    if (sp == 'u' || sp == 'x' || sp == 'X' || sp == 'o') return ColKind::Uint32;
    return ColKind::Double;
}

Value mergeCollectRun(keel::ArrayRef<Value> cols, ColKind kind, keel::Allocator *mr)
{
    if (cols.size() == 1u)
        return cols[0];
    const keel::usize nrows = cols[0].dims().rows();
    const keel::usize ncols = cols.size();
    if (kind == ColKind::CellStr) {
        Value out = cells::create(nrows, ncols, mr);
        for (keel::usize c = 0u; c < ncols; ++c) {
            for (keel::usize r = 0u; r < nrows; ++r)
                cells::atMut(out, c * nrows + r) = cells::at(cols[c], r);
        }
        return out;
    }
    const ValueType vt = (kind == ColKind::Int32) ? ValueType::INT32
                       : (kind == ColKind::Uint32) ? ValueType::UINT32 : ValueType::DOUBLE;
    Value out = Value::matrix(nrows, ncols, vt, mr);
    if (nrows == 0u)
        return out;
    for (keel::usize c = 0u; c < ncols; ++c) {
        const keel::usize off = c * nrows;
        if (kind == ColKind::Int32) {
            keel::copy_n(cols[c].data<keel::i32>(), nrows, out.dataMut<keel::i32>() + off);
        } else if (kind == ColKind::Uint32) {
            keel::copy_n(cols[c].data<keel::u32>(), nrows, out.dataMut<keel::u32>() + off);
        } else {
            keel::copy_n(cols[c].data<keel::f64>(), nrows, out.dataMut<keel::f64>() + off);
        }
    }
    return out;
}

} // namespace

void textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> optsArgs,
              FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!fmt.isText())
        throw Error("textscan: requires (source, format [, N] [, opt, value ...])");

    keel::String ownedInput;
    keel::StringRef input;
    FsContext::OpenFile *srcFile = nullptr;
    if (src.isText()) {
        ownedInput = src.toString();
        input = ownedInput.as_ref();
    } else if (src.isScalar()) {
        FsContext &fsc = detail::requireMutFs(fs, "textscan");
        const keel::i32 fid = keel::as<keel::i32>(src.toScalar());
        srcFile = fsc.findFile(fid);
        if (!srcFile || !srcFile->forRead)
            throw Error("textscan: invalid file identifier");
        input = keel::StringRef(srcFile->buffer.data() + srcFile->cursor,
                                srcFile->buffer.size() - srcFile->cursor);
    } else {
        throw Error("textscan: source must be a file identifier or char array");
    }

    const keel::String fmtStr = fmt.toString();
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    auto convs = parseTextscanFormat(fmtStr.as_ref(), scratch.allocator());

    keel::usize argIdx = 0u;
    keel::usize cycleCap = keel::Limits<keel::usize>::kMax;
    if (argIdx < optsArgs.size() && optsArgs[argIdx].isScalar() && !optsArgs[argIdx].isText()) {
        const keel::f64 d = optsArgs[argIdx].toScalar();
        if (!keel::is_inf(d)) {
            if (d < 0.0 || !keel::is_finite(d))
                throw Error("textscan: N must be Inf or a non-negative integer");
            cycleCap = keel::as<keel::usize>(d);
        }
        ++argIdx;
    }

    TextscanOptions opts{scratch.allocator()};
    argcheck::ArgParser parser(optsArgs.slice(argIdx), "textscan", 3u + argIdx);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("delimiter")) {
            if (val.isText()) {
                opts.delimiters.assign(val.toString().as_ref());
            } else if (val.isCell()) {
                opts.delimiters.clear();
                for (keel::usize i = 0u; i < val.numel(); ++i) {
                    const Value &d = cells::at(val, i);
                    if (d.isText()) opts.delimiters.append(d.toString().as_ref());
                }
            } else {
                throw Error("textscan: 'Delimiter' must be a char array or cell");
            }
        } else if (name.equals_ignore_ascii_case("endofline")) {
            if (!val.isText())
                throw Error("textscan: 'EndOfLine' must be a char array");
            opts.endOfLine.assign(val.toString().as_ref());
        } else if (name.equals_ignore_ascii_case("headerlines")) {
            const keel::f64 d = val.toScalar();
            if (d < 0.0 || !keel::is_finite(d))
                throw Error("textscan: 'HeaderLines' must be a non-negative integer");
            opts.headerLines = keel::as<keel::usize>(d);
        } else if (name.equals_ignore_ascii_case("commentstyle")) {
            if (!val.isText())
                throw Error("textscan: 'CommentStyle' must be a char array");
            opts.commentStyle.assign(val.toString().as_ref());
        } else if (name.equals_ignore_ascii_case("treatasempty")) {
            if (val.isText()) {
                opts.treatAsEmpty.push_back(keel::String::from(val.toString().as_ref(), scratch.allocator()));
            } else if (val.isCell()) {
                for (keel::usize i = 0u; i < val.numel(); ++i) {
                    const Value &e = cells::at(val, i);
                    if (e.isText())
                        opts.treatAsEmpty.push_back(keel::String::from(e.toString().as_ref(), scratch.allocator()));
                }
            } else {
                throw Error("textscan: 'TreatAsEmpty' must be a char array or cell");
            }
        } else if (name.equals_ignore_ascii_case("multipledelimsasone")) {
            if (!val.isScalar() && !val.isLogical())
                throw Error("textscan: 'MultipleDelimsAsOne' must be logical/numeric");
            opts.multipleDelimsAsOne = (val.toScalar() != 0.0);
        } else if (name.equals_ignore_ascii_case("collectoutput")) {
            if (!val.isScalar() && !val.isLogical())
                throw Error("textscan: 'CollectOutput' must be logical/numeric");
            opts.collectOutput = (val.toScalar() != 0.0);
        } else if (name.equals_ignore_ascii_case("emptyvalue")) {
            if (!val.isScalar())
                throw Error("textscan: 'EmptyValue' must be a numeric scalar");
            opts.emptyValue = val.toScalar();
        } else {
            throw Error(keel::format("textscan: unsupported option '{}'", name));
        }
    });

    const bool useWsDefault = opts.delimiters.empty();
    keel::usize pos = 0u;

    auto isEol = [&opts](char c) { return opts.endOfLine.find(c) != keel::kInvalidIndex; };
    auto isWs = [](char c) { return c == ' ' || c == '\t' || c == '\f' || c == '\v'; };
    auto isExplicitDelim = [&opts](char c) { return opts.delimiters.find(c) != keel::kInvalidIndex; };
    auto atComment = [&opts, &input, &pos]() -> bool {
        return !opts.commentStyle.empty()
            && input.substr(pos).starts_with(opts.commentStyle.as_ref());
    };
    auto isEmpty = [&opts](keel::StringRef tok) {
        for (const auto &e : opts.treatAsEmpty)
            if (e == tok) return true;
        return false;
    };

    for (keel::usize h = 0u; h < opts.headerLines && pos < input.size(); ++h) {
        while (pos < input.size() && !isEol(input[pos])) ++pos;
        if (pos < input.size()) {
            if (input[pos] == '\r') {
                ++pos;
                if (pos < input.size() && input[pos] == '\n')
                    ++pos;
            } else {
                ++pos;
            }
        }
    }

    auto skipLeading = [&]() {
        while (pos < input.size()) {
            if (atComment()) {
                while (pos < input.size() && !isEol(input[pos])) ++pos;
                continue;
            }
            const char c = input[pos];
            if (isEol(c) || isWs(c)) { ++pos; continue; }
            break;
        }
    };

    auto consumeBoundary = [&]() -> bool {
        if (useWsDefault) {
            const keel::usize before = pos;
            while (pos < input.size()) {
                if (atComment()) {
                    while (pos < input.size() && !isEol(input[pos])) ++pos;
                    continue;
                }
                const char c = input[pos];
                if (isWs(c) || isEol(c)) { ++pos; continue; }
                break;
            }
            return pos > before;
        }
        for (;;) {
            while (pos < input.size() && isWs(input[pos])) ++pos;
            if (atComment()) {
                while (pos < input.size() && !isEol(input[pos])) ++pos;
            }
            if (pos >= input.size()) return false;

            const char c = input[pos];
            if (isEol(c)) {
                while (pos < input.size() && isEol(input[pos])) ++pos;
                while (pos < input.size() && isWs(input[pos])) ++pos;
                if (atComment()) continue;
                return true;
            }
            break;
        }
        const char c = input[pos];
        if (!isExplicitDelim(c)) return false;

        ++pos;
        if (opts.multipleDelimsAsOne) {
            while (pos < input.size() && isExplicitDelim(input[pos])) ++pos;
        }
        while (pos < input.size() && isWs(input[pos])) ++pos;
        return true;
    };

    auto readField = [&]() -> keel::StringRef {
        const keel::usize start = pos;
        while (pos < input.size()) {
            const char c = input[pos];
            if (atComment()) break;
            if (isEol(c)) break;
            if (useWsDefault) {
                if (isWs(c)) break;
            } else {
                if (isExplicitDelim(c)) break;
            }
            ++pos;
        }
        keel::usize end = pos;
        if (!useWsDefault) {
            while (end > start && isWs(input[end - 1u])) --end;
        }
        return input.substr(start, end - start);
    };

    keel::Array<keel::Array<keel::f64>> numCols(scratch.allocator());
    keel::Array<keel::Array<keel::String>> strCols(scratch.allocator());
    numCols.reserve(convs.size());
    strCols.reserve(convs.size());
    for (keel::usize ci = 0u; ci < convs.size(); ++ci) {
        numCols.emplace_back(scratch.allocator());
        strCols.emplace_back(scratch.allocator());
    }

    keel::Array<StagedNum> stageNum(scratch.allocator());
    keel::Array<StagedStr> stageStr(scratch.allocator());
    keel::usize cycles = 0u;

    skipLeading();
    bool atFirstField = true;

    while (cycles < cycleCap) {
        if (pos >= input.size()) break;

        const keel::usize savedPos = pos;
        const bool savedFirst = atFirstField;
        stageNum.clear();
        stageStr.clear();
        bool fullCycle = true;

        for (keel::usize i = 0u; i < convs.size(); ++i) {
            if (!atFirstField) {
                if (!consumeBoundary()) { fullCycle = false; break; }
            }
            atFirstField = false;

            keel::StringRef tok = readField();
            const bool coercedEmpty = !tok.empty() && isEmpty(tok);
            if (coercedEmpty) tok = {};

            const TextscanConv &c = convs[i];
            if (tok.empty()) {
                if (!coercedEmpty && useWsDefault) {
                    fullCycle = false;
                    break;
                }
                if (c.suppress) continue;
                if (c.spec == 's')
                    stageStr.push_back({i, keel::String(scratch.allocator())});
                else
                    stageNum.push_back({i, opts.emptyValue});
                continue;
            }

            if (c.width > 0 && keel::as<keel::i32>(tok.size()) > c.width)
                tok = tok.substr(0u, keel::as<keel::usize>(c.width));

            if (c.spec == 's') {
                if (!c.suppress)
                    stageStr.push_back({i, keel::String::from(tok, scratch.allocator())});
                continue;
            }

            keel::f64 v = 0.0;
            bool parsedOk = false;
            switch (c.spec) {
            case 'd': case 'i': {
                if (auto r = keel::parse_i64(tok, 10); r.is_ok()) {
                    v = keel::as<keel::f64>(r.value());
                    parsedOk = true;
                }
                break;
            }
            case 'u': {
                if (auto r = keel::parse_u64(tok, 10); r.is_ok()) {
                    v = keel::as<keel::f64>(r.value());
                    parsedOk = true;
                }
                break;
            }
            case 'f': case 'e': case 'g': case 'E': case 'G': {
                if (auto r = keel::parse_f64(tok); r.is_ok()) {
                    v = r.value();
                    parsedOk = true;
                }
                break;
            }
            case 'x': case 'X': {
                keel::StringRef hx = tok;
                if (hx.size() >= 2u && hx[0] == '0' && (hx[1] == 'x' || hx[1] == 'X'))
                    hx = hx.substr(2u);
                if (auto r = keel::parse_u64(hx, 16); r.is_ok()) {
                    v = keel::as<keel::f64>(r.value());
                    parsedOk = true;
                }
                break;
            }
            case 'o': {
                if (auto r = keel::parse_u64(tok, 8); r.is_ok()) {
                    v = keel::as<keel::f64>(r.value());
                    parsedOk = true;
                }
                break;
            }
            }
            if (!parsedOk) { fullCycle = false; break; }
            if (!c.suppress) stageNum.push_back({i, v});
        }

        if (!fullCycle) {
            pos = savedPos;
            atFirstField = savedFirst;
            break;
        }

        for (auto &p : stageNum) numCols[p.col].push_back(p.val);
        for (auto &p : stageStr) strCols[p.col].push_back(keel::move(p.val));
        ++cycles;
    }

    if (srcFile)
        srcFile->cursor += pos;
    const keel::usize reportPos = srcFile ? srcFile->cursor : pos;

    keel::Array<Value> rawCols(scratch.allocator());
    keel::Array<ColKind> colKinds(scratch.allocator());
    for (keel::usize i = 0u; i < convs.size(); ++i) {
        if (convs[i].suppress) continue;
        const ColKind ck = colKindForSpec(convs[i].spec);
        colKinds.push_back(ck);
        if (ck == ColKind::CellStr) {
            const keel::usize k = strCols[i].size();
            Value inner = cells::create(k, 1u, mr);
            for (keel::usize j = 0u; j < k; ++j)
                cells::atMut(inner, j) = Value::fromString(strCols[i][j], mr);
            rawCols.push_back(keel::move(inner));
        } else {
            const keel::usize k = numCols[i].size();
            const ValueType vt = (ck == ColKind::Int32) ? ValueType::INT32
                               : (ck == ColKind::Uint32) ? ValueType::UINT32 : ValueType::DOUBLE;
            Value col = Value::matrix(k, (k == 0u && vt == ValueType::DOUBLE) ? 0u : 1u, vt, mr);
            if (ck == ColKind::Int32) {
                keel::i32 *dst = col.dataMut<keel::i32>();
                for (keel::usize j = 0u; j < k; ++j)
                    dst[j] = keel::is_nan(numCols[i][j]) ? keel::i32{0} : keel::round_sat<keel::i32>(numCols[i][j]);
            } else if (ck == ColKind::Uint32) {
                keel::u32 *dst = col.dataMut<keel::u32>();
                for (keel::usize j = 0u; j < k; ++j)
                    dst[j] = keel::is_nan(numCols[i][j]) ? keel::u32{0} : keel::round_sat<keel::u32>(numCols[i][j]);
            } else if (k > 0u) {
                keel::copy_n(numCols[i].data(), k, col.dataMut<keel::f64>());
            }
            rawCols.push_back(keel::move(col));
        }
    }

    Value result;
    if (!opts.collectOutput || rawCols.empty()) {
        result = cells::create(1u, rawCols.size(), mr);
        for (keel::usize i = 0u; i < rawCols.size(); ++i)
            cells::atMut(result, i) = keel::move(rawCols[i]);
    } else {
        keel::Array<Value> merged(scratch.allocator());
        keel::usize i = 0u;
        while (i < rawCols.size()) {
            keel::usize j = i + 1u;
            while (j < rawCols.size() && colKinds[j] == colKinds[i])
                ++j;
            merged.push_back(mergeCollectRun(
                keel::ArrayRef<Value>(rawCols.data() + i, j - i), colKinds[i], mr));
            i = j;
        }
        result = cells::create(1u, merged.size(), mr);
        for (keel::usize k = 0u; k < merged.size(); ++k)
            cells::atMut(result, k) = keel::move(merged[k]);
    }
    if (!outs.empty())
        outs[0] = keel::move(result);
    if (outs.size() > 1u)
        outs[1] = Value::scalar(keel::as<keel::f64>(reportPos), mr);
}

void textread(const Value &filename, const Value &fmt, keel::ArrayRef<Value> opts,
              PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!filename.isText())
        throw Error("textread: first argument must be a filename string",
                    0, 0, "textread", "", "nk:textread:badFilename");

    FsContext *fsc = ctx ? ctx->fsContextMutPtr() : nullptr;
    FsContext localFs;
    if (!fsc) {
        localFs.registerVirtualFS(keel::make_unique<NativeFS>());
        fsc = &localFs;
    }

    const keel::String fname = filename.toString();
    keel::i32 fid = fsc->openFile(fname.as_ref(), "r");
    if (fid < 0 && ctx) {
        auto rp = ctx->resolvePath(fname.as_ref());
        if (rp.fs && rp.fs->exists(rp.path.as_ref()))
            fid = fsc->openFile(rp.path.as_ref(), "r");
    }
    if (fid < 0)
        throw Error(keel::format("textread: file not found '{}'", fname),
                    0, 0, "textread", "", "nk:textread:fileNotFound");

    struct FidGuard {
        FsContext &fs;
        keel::i32 id;
        ~FidGuard() { fs.closeFile(id); }
    } guard{*fsc, fid};

    const Value fmtArg = !fmt.isUnset() ? fmt : Value::fromString("%f", mr);
    Value cellOut;
    textscan(Value::scalar(keel::as<keel::f64>(fid), mr), fmtArg, opts, fsc,
             keel::MutArrayRef<Value>(&cellOut, 1u), mr);
    const keel::usize nCols = cellOut.isCell() ? cellOut.numel() : 0u;
    const keel::usize want = outs.empty() ? 1u : outs.size();
    if (want > nCols)
        throw Error(keel::format("textread: requested {} outputs, but format specifies only {}", want, nCols),
                    0, 0, "textread", "", "nk:textread:tooManyOutputs");
    for (keel::usize i = 0u; i < want && i < outs.size(); ++i) {
        Value col = cells::at(cellOut, i);
        if (col.isNumeric() && !col.isComplex()
            && col.type() != ValueType::DOUBLE && col.type() != ValueType::SINGLE) {
            Value dbl = Value::forDims(col.dims(), ValueType::DOUBLE, mr);
            if (col.numel() > 0u) coerce::copyAsDouble(col, dbl.dataMut<keel::f64>());
            col = keel::move(dbl);
        }
        outs[i] = keel::move(col);
    }
}

namespace detail {

void io_textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts, PluginContext *ctx,
                 keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    textscan(src, fmt, opts, ctxFsMut(ctx), outs, mr);
}

} // namespace detail

} // namespace numkit::io
