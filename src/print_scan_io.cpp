// src/print_scan_io.cpp
//
// Formatted console/stream/file I/O: disp, display, fprintf, fscanf, textscan, textread.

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
#include <keel/utf8.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/object.hpp>
#include <numkit/value/text_format.hpp>

namespace numkit::io {

namespace {

keel::String formatObjectDisplayLocal(PluginContext *ctx, keel::StringRef name, const Value &obj)
{
    const keel::StringRef clsName = obj.objectClassNameRef();
    const BuiltinClass *cls = ctx ? ctx->findClass(clsName) : nullptr;
    keel::String body;
    const keel::usize n = obj.objectCount();
    if (cls && cls->dispText) {
        body = cls->dispText(obj);
    }
    if (body.empty()) {
        if (n == 1u) {
            body = keel::format("  {}\n", clsName);
        } else {
            const Dims &d = obj.dims();
            keel::String hdr = keel::format("  {}\xC3\x97{} {} array", d.rows(), d.cols(), clsName);
            if (cls && !cls->propNames.empty()) {
                hdr.append(" with properties:\n\n");
                for (const auto &p : cls->propNames)
                    keel::format_into(hdr, "    {}\n", p);
            } else {
                hdr.push_back('\n');
            }
            body = keel::move(hdr);
        }
    }
    if (name.empty())
        return body;
    return keel::format("{} =\n\n{}\n", name, body);
}

void displayObjectLocal(PluginContext *ctx, keel::StringRef name, const Value &obj)
{
    if (!ctx) return;
    const BuiltinClass *cls = ctx->findClass(obj.objectClassNameRef());
    if (cls && obj.objectCount() == 1u) {
        auto call = [&](const ObjectMethod &m) {
            Value self = obj;
            Value outBuf[1];
            CallContext cctx{ctx, nullptr};
            m(self, keel::ArrayRef<Value>(nullptr, 0u), 0u, keel::MutArrayRef<Value>(outBuf, 1u), cctx);
        };
        if (const auto *m = cls->methods.get("display")) {
            call(*m);
            return;
        }
        if (const auto *m = cls->methods.get("disp")) {
            if (!name.empty())
                ctx->outputText(keel::format("{} =\n\n", name));
            call(*m);
            if (!name.empty())
                ctx->outputText("\n");
            return;
        }
    }
    ctx->outputText(formatObjectDisplayLocal(ctx, name, obj));
}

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

keel::usize fprintfImpl(PluginContext *ctx, keel::ArrayRef<Value> args, keel::Allocator *mr)
{
    if (args.empty())
        return 0u;
    if (!mr && ctx)
        mr = ctx->allocator();

    keel::i32 fid = 1;
    keel::usize fmtIdx = 0u;
    if (args.size() >= 2u && args[0].isScalar() && args[1].isText()) {
        fid = keel::as<keel::i32>(args[0].toScalar());
        fmtIdx = 1u;
    }
    if (!args[fmtIdx].isText())
        return 0u;

    const keel::String fmtStr = args[fmtIdx].toString();
    const keel::String result = formatCyclic(fmtStr.as_ref(), args, fmtIdx + 1u, mr);

    if (fid == 1 || fid == 2) {
        if (ctx)
            ctx->outputText(result);
    } else if (fid >= 3) {
        FsContext *fsc = ctx ? ctx->fsContextMutPtr() : nullptr;
        auto *f = fsc ? fsc->findFile(fid) : nullptr;
        if (!f || !f->forWrite)
            throw Error("fprintf: invalid file identifier");
        const keel::usize writePos = f->appendOnly ? f->buffer.size() : f->cursor;
        if (writePos + result.size() > f->buffer.size())
            f->buffer.resize(writePos + result.size());
        if (!result.empty())
            keel::mem_copy(f->buffer.data() + writePos, result.data(), result.size());
        f->cursor = writePos + result.size();
    } else {
        throw Error("fprintf: invalid file identifier");
    }
    return result.size();
}

} // namespace

void disp(const Value &v, PluginContext *ctx, keel::Allocator *)
{
    if (!ctx) return;
    if (v.isObject()) {
        displayObjectLocal(ctx, "", v);
        return;
    }
    ctx->outputText(dispFormat(v));
}

void display(const Value &v, const Value &name, PluginContext *ctx, keel::Allocator *mr)
{
    if (!ctx) return;
    const keel::String nm = (!name.isUnset() && name.isText())
                                ? name.toString()
                                : keel::String("ans", mr ? mr : ctx->allocator());
    if (v.isObject()) {
        displayObjectLocal(ctx, nm.as_ref(), v);
        return;
    }
    ctx->outputText(v.formatDisplay(nm.as_ref(), mr));
}

Value fprintf(const Value &first, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<Value> args(scratch.allocator());
    args.reserve(1u + opts.size());
    args.push_back(first);
    for (keel::usize i = 0u; i < opts.size(); ++i)
        args.push_back(opts[i]);
    const keel::usize count = fprintfImpl(ctx, args.as_ref(), mr);
    return Value::scalar(keel::as<keel::f64>(count), mr);
}

void fscanf(const Value &fid, const Value &fmt, const Value &szVal,
            FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "fscanf");
    if (!fid.isScalar() || !fmt.isText())
        throw Error("fscanf: requires (fid, format [, size])");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f || !f->forRead)
        throw Error("fscanf: invalid file identifier");

    SizeSpec sz{SizeSpec::Kind::Flat, keel::Limits<keel::usize>::kMax, 0u, 0u};
    if (!szVal.isUnset())
        sz = parseReadSize(szVal, "fscanf");

    const keel::StringRef input(f->buffer.data() + f->cursor, f->buffer.size() - f->cursor);
    const keel::String fmtStr = fmt.toString();

    ScanfOut r{0u, 0u};
    scanfEmit(input, fmtStr.as_ref(), sz, outs, r, mr);
    f->cursor += r.bytesConsumed;

    if (f->cursor >= f->buffer.size())
        f->lastError = keel::String::from("End of file reached.");
    else if (sz.limit != keel::Limits<keel::usize>::kMax && r.count < sz.limit)
        f->lastError = keel::String::from("Matching failure.");
}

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
                    const Value &d = val.cellAt(i);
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
                    const Value &e = val.cellAt(i);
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

    keel::usize nonSup = 0u;
    for (auto &c : convs) if (!c.suppress) ++nonSup;
    Value result = Value::cell(1u, nonSup, mr);
    keel::usize slot = 0u;
    for (keel::usize i = 0u; i < convs.size(); ++i) {
        if (convs[i].suppress) continue;
        if (convs[i].spec == 's') {
            const keel::usize k = strCols[i].size();
            Value inner = Value::cell(k, 1u, mr);
            for (keel::usize j = 0u; j < k; ++j)
                inner.cellAt(j) = Value::fromString(strCols[i][j], mr);
            result.cellAt(slot++) = keel::move(inner);
        } else {
            const keel::usize k = numCols[i].size();
            const char sp = convs[i].spec;
            const bool isI32 = (sp == 'd' || sp == 'i');
            const bool isU32 = (sp == 'u' || sp == 'x' || sp == 'X' || sp == 'o');
            const ValueType vt = isI32 ? ValueType::INT32 : (isU32 ? ValueType::UINT32 : ValueType::DOUBLE);
            Value col = Value::matrix(k, (k == 0u && vt == ValueType::DOUBLE) ? 0u : 1u, vt, mr);
            if (isI32) {
                keel::i32 *dst = col.int32DataMut();
                for (keel::usize j = 0u; j < k; ++j)
                    dst[j] = keel::is_nan(numCols[i][j]) ? keel::i32{0} : keel::round_sat<keel::i32>(numCols[i][j]);
            } else if (isU32) {
                keel::u32 *dst = col.uint32DataMut();
                for (keel::usize j = 0u; j < k; ++j)
                    dst[j] = keel::is_nan(numCols[i][j]) ? keel::u32{0} : keel::round_sat<keel::u32>(numCols[i][j]);
            } else if (k > 0u) {
                keel::copy_n(numCols[i].data(), k, col.doubleDataMut());
            }
            result.cellAt(slot++) = keel::move(col);
        }
    }
    if (!outs.empty())
        outs[0] = keel::move(result);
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
    for (keel::usize i = 0u; i < want && i < outs.size(); ++i)
        outs[i] = cellOut.cellAt(i);
}

namespace detail {

void io_disp(const Value &v, PluginContext *ctx, keel::Allocator *mr) { disp(v, ctx, mr); }
void io_display(const Value &v, const Value &name, PluginContext *ctx, keel::Allocator *mr) { display(v, name, ctx, mr); }

void io_fscanf(const Value &fid, const Value &fmt, const Value &sz, PluginContext *ctx,
               keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    fscanf(fid, fmt, sz, ctxFsMut(ctx), outs, mr);
}

void io_textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts, PluginContext *ctx,
                 keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    textscan(src, fmt, opts, ctxFsMut(ctx), outs, mr);
}

namespace {

void builtin_fprintf(keel::ArrayRef<Value> args, keel::usize nargout,
                     keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    argcheck::checkNargin(args.size(), 1u, "fprintf");
    const bool toFile = (args.size() >= 2u && args[0].isNumeric() && args[0].numel() == 1u
                         && args[0].toScalar() >= 3.0);
    keel::Allocator *mr = ctx.engine ? ctx.engine->allocator() : nullptr;
    const keel::usize count = fprintfImpl(ctx.engine, args, mr);
    if ((nargout >= 1u || toFile) && !outs.empty())
        outs[0] = Value::scalar(keel::as<keel::f64>(count), mr);
}

} // namespace

void registerFprintfBuiltin(PluginContext &ctx)
{
    static constexpr BuiltinEntry kEntry[] = {
        {"fprintf", &builtin_fprintf},
    };
    ctx.registerFunctions("", keel::ArrayRef<BuiltinEntry>(kEntry));
}

} // namespace detail

} // namespace numkit::io
