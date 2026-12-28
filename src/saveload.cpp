// src/saveload.cpp
//
// Workspace-persistence builtins (save / load) dispatching between ASCII and binary .mat backends.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/sys/vfs.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/string_ops.hpp>

namespace numkit::io::detail {

struct SaveMatFlags {
    keel::i32 matVersion = 5;
    bool explicitVersion = false;
    bool noCompression = false;
    bool appendMode = false;
    keel::String structVarName;
};

void saveAsciiCtx(PluginContext *ctx, Environment *env,
                  keel::StringRef filename,
                  keel::ArrayRef<keel::String> varnames,
                  bool asciiDouble = true,
                  bool asciiTabs = false);

void loadAsciiCtx(PluginContext *ctx, Environment *env,
                  keel::StringRef filename,
                  keel::MutArrayRef<Value> outs);

void saveMatCtx(PluginContext *ctx, Environment *env,
                keel::StringRef filename,
                keel::ArrayRef<keel::String> varnames,
                const SaveMatFlags &flags);

void loadMatCtx(PluginContext *ctx, Environment *env,
                keel::StringRef filename,
                keel::ArrayRef<keel::String> varnames,
                keel::MutArrayRef<Value> outs);

void registerFprintfBuiltin(PluginContext &ctx);

namespace {

bool extractScalarTextArg(const Value &v, keel::String &out)
{
    if (!v.isText())
        return false;
    if (v.type() == ValueType::STRING) {
        if (v.numel() != 1u) return false;
        out = numkit::strings::elem(v, 0u);
        return true;
    }
    out = v.toString();
    return true;
}

bool endsWithIgnoreCase(keel::StringRef s, keel::StringRef suffix)
{
    if (s.size() < suffix.size()) return false;
    for (keel::usize i = 0u; i < suffix.size(); ++i) {
        const char a = s[s.size() - suffix.size() + i];
        const char b = suffix[i];
        if (keel::to_ascii_lower(a) != keel::to_ascii_lower(b))
            return false;
    }
    return true;
}

void saveImpl(PluginContext *ctx, Environment *env, keel::ArrayRef<Value> args)
{
    keel::String filename;
    if (args.empty() || !extractScalarTextArg(args[0], filename))
        throw Error("save: filename required");
    if (ctx)
        ctx->syncEnv(env);

    enum class Mode { Auto, Ascii, Mat };
    Mode mode = Mode::Auto;
    bool asciiDouble = true;
    bool asciiTabs = false;
    SaveMatFlags matFlags{};
    matFlags.matVersion = 5;

    keel::Allocator *alloc = ctx ? ctx->allocator() : nullptr;
    keel::ArenaTemp scratch = keel::get_scratch(alloc);
    keel::Array<keel::String> varnames(scratch.allocator());
    for (keel::usize i = 1u; i < args.size(); ++i) {
        keel::String s;
        if (!extractScalarTextArg(args[i], s))
            continue;
        if (s == "-ascii") { mode = Mode::Ascii; continue; }
        if (s == "-double") { mode = Mode::Ascii; asciiDouble = true; continue; }
        if (s == "-tabs") { mode = Mode::Ascii; asciiTabs = true; continue; }
        if (s == "-mat") { mode = Mode::Mat; continue; }
        if (s == "-v4") { mode = Mode::Mat; matFlags.matVersion = 4; matFlags.explicitVersion = true; continue; }
        if (s == "-v6") { mode = Mode::Mat; matFlags.matVersion = 6; matFlags.explicitVersion = true; continue; }
        if (s == "-v7") { mode = Mode::Mat; matFlags.matVersion = 7; matFlags.explicitVersion = true; continue; }
        if (s == "-v7.3") { mode = Mode::Mat; matFlags.matVersion = 73; matFlags.explicitVersion = true; continue; }
        if (s == "-nocompression") { mode = Mode::Mat; matFlags.noCompression = true; continue; }
        if (s == "-append") { mode = Mode::Mat; matFlags.appendMode = true; continue; }
        if (s == "-struct") {
            mode = Mode::Mat;
            if (i + 1u >= args.size() || !extractScalarTextArg(args[i + 1u], matFlags.structVarName)) {
                throw Error("save: -struct requires a struct variable name");
            }
            ++i;
            continue;
        }
        if (!s.empty() && s.front() == '-')
            throw Error(keel::format("save: unsupported flag '{}'", s));
        varnames.push_back(keel::move(s));
    }

    if (mode == Mode::Auto) {
        if (endsWithIgnoreCase(filename.as_ref(), ".mat")) {
            mode = Mode::Mat;
        } else if (filename.find('.') == keel::kInvalidIndex) {
            filename.append(".mat");
            mode = Mode::Mat;
        } else {
            mode = Mode::Ascii;
        }
    } else if (mode == Mode::Mat && filename.find('.') == keel::kInvalidIndex) {
        filename.append(".mat");
    }

    if (mode == Mode::Mat) {
        saveMatCtx(ctx, env, filename.as_ref(), varnames.as_ref(), matFlags);
    } else {
        saveAsciiCtx(ctx, env, filename.as_ref(), varnames.as_ref(), asciiDouble, asciiTabs);
    }
}

void loadImpl(PluginContext *ctx, Environment *env, keel::ArrayRef<Value> args,
              keel::MutArrayRef<Value> outs)
{
    keel::String filename;
    if (args.empty() || !extractScalarTextArg(args[0], filename))
        throw Error("load: filename required");

    enum class Mode { Auto, Ascii, Mat };
    Mode mode = Mode::Auto;
    keel::Allocator *alloc = ctx ? ctx->allocator() : nullptr;
    keel::ArenaTemp scratch = keel::get_scratch(alloc);
    keel::Array<keel::String> varnames(scratch.allocator());
    for (keel::usize i = 1u; i < args.size(); ++i) {
        keel::String s;
        if (!extractScalarTextArg(args[i], s)) continue;
        if (s == "-ascii") { mode = Mode::Ascii; continue; }
        if (s == "-mat" || s == "-v4" || s == "-v6" || s == "-v7" || s == "-v7.3") {
            mode = Mode::Mat;
            continue;
        }
        if (!s.empty() && s.front() == '-')
            throw Error(keel::format("load: unsupported flag '{}'", s));
        varnames.push_back(keel::move(s));
    }

    auto fileExists = [&](keel::StringRef cand) -> bool {
        try {
            auto rp = resolveWithCtx(ctx, cand);
            if (!rp.fs || !rp.fs->exists(rp.path.as_ref())) return false;
            auto st = rp.fs->stat(rp.path.as_ref());
            return st && st->kind == FileStat::Kind::File;
        } catch (...) {
            return false;
        }
    };

    const bool hasExt = filename.find('.') != keel::kInvalidIndex;
    keel::String withMat = keel::format("{}.mat", filename);
    if (!hasExt && fileExists(withMat.as_ref())) {
        filename = keel::move(withMat);
    } else if (!fileExists(filename.as_ref())) {
        if (!endsWithIgnoreCase(filename.as_ref(), ".mat") && fileExists(withMat.as_ref())) {
            filename = keel::move(withMat);
        }
    }

    if (mode == Mode::Auto)
        mode = endsWithIgnoreCase(filename.as_ref(), ".mat") ? Mode::Mat : Mode::Ascii;

    if (mode == Mode::Mat) {
        loadMatCtx(ctx, env, filename.as_ref(), varnames.as_ref(), outs);
    } else {
        loadAsciiCtx(ctx, env, filename.as_ref(), outs);
    }
}

void rt_save(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &ctx)
{
    saveImpl(ctx.engine, ctx.env, args);
}

void rt_load(keel::ArrayRef<Value> args, keel::usize nargout, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    const keel::usize want = (nargout < outs.size()) ? nargout : outs.size();
    loadImpl(ctx.engine, ctx.env, args, keel::MutArrayRef<Value>(outs.data(), want));
}

} // namespace

void registerRuntimeIo(PluginContext &ctx)
{
    registerFprintfBuiltin(ctx);
    static constexpr BuiltinEntry kSaveLoadEntries[] = {
        {"save", &rt_save},
        {"load", &rt_load},
    };
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kSaveLoadEntries), ExportScope::CoreBuiltin);
}

} // namespace numkit::io::detail
