// src/print_scan_io.cpp
//
// Formatted console/stream/file I/O: disp, display, fprintf, fscanf.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/object.hpp>
#include <numkit/value/text_format.hpp>

namespace numkit::io {

namespace {

keel::String formatObjectDisplayLocal(PluginContext *ctx, keel::StringRef name, const Value &obj)
{
    const keel::StringRef clsName = objects::classNameRef(obj);
    const BuiltinClass *cls = ctx ? ctx->findClass(clsName) : nullptr;
    keel::String body;
    const keel::usize n = objects::count(obj);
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
    const BuiltinClass *cls = ctx->findClass(objects::classNameRef(obj));
    if (cls && objects::count(obj) == 1u) {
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
    ctx->outputText(formatDisplay(v, nm.as_ref(), mr));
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

namespace detail {

void io_disp(const Value &v, PluginContext *ctx, keel::Allocator *mr) { disp(v, ctx, mr); }
void io_display(const Value &v, const Value &name, PluginContext *ctx, keel::Allocator *mr) { display(v, name, ctx, mr); }

void io_fscanf(const Value &fid, const Value &fmt, const Value &sz, PluginContext *ctx,
               keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    fscanf(fid, fmt, sz, ctxFsMut(ctx), outs, mr);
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
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kEntry), ExportScope::CoreBuiltin);
}

} // namespace detail

} // namespace numkit::io
