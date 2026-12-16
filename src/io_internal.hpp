// src/io_internal.hpp
//
// Private internal helpers and builtin dispatch declarations shared across
// modules/io implementation translation units.
#pragma once

#include <keel/core.h>
#include <keel/format.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>
#include <keel/array.h>

#include <numkit/io.hpp>
#include <numkit/sys/fs_context.hpp>
#include <numkit/sys/plugin.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/value.hpp>

namespace keel::csv {
struct MatrixReadOptions;
}
namespace keel::matfile {
struct MatArray;
}

namespace numkit::io::detail {

inline const FsContext &effectiveFs(const FsContext *fs)
{
    return fs ? *fs : FsContext::defaultNative();
}

inline FsContext &requireMutFs(FsContext *fs, keel::StringRef fnName)
{
    if (!fs) {
        throw Error(keel::format("{}: filesystem context required", fnName),
                    0, 0, fnName, "", keel::format("nk:{}:noFsContext", fnName));
    }
    return *fs;
}

inline FsContext *ctxFsMut(PluginContext *ctx) noexcept
{
    return ctx ? ctx->fsContextMutPtr() : nullptr;
}

inline keel::String requireTextArg(const Value &v, keel::StringRef msg, keel::StringRef fn, keel::StringRef id)
{
    if (!v.isText())
        throw Error(msg, 0, 0, fn, "", id);
    return v.toString();
}

inline keel::usize lastSepPos(keel::StringRef s) noexcept
{
    for (keel::usize i = s.size(); i > 0u; --i) {
        if (s[i - 1u] == '/' || s[i - 1u] == '\\')
            return i - 1u;
    }
    return keel::kInvalidIndex;
}

inline bool hasWildcard(keel::StringRef s) noexcept
{
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '*' || s[i] == '?')
            return true;
    }
    return false;
}

inline bool globMatch(keel::StringRef pat, keel::StringRef text) noexcept
{
    keel::usize pi = 0u, ti = 0u;
    keel::usize starPi = keel::kInvalidIndex, starTi = 0u;
    while (ti < text.size()) {
        if (pi < pat.size() && (pat[pi] == '?' || pat[pi] == text[ti])) {
            ++pi;
            ++ti;
        } else if (pi < pat.size() && pat[pi] == '*') {
            starPi = pi++;
            starTi = ti;
        } else if (starPi != keel::kInvalidIndex) {
            pi = starPi + 1u;
            ti = ++starTi;
        } else {
            return false;
        }
    }
    while (pi < pat.size() && pat[pi] == '*')
        ++pi;
    return pi == pat.size();
}

inline FsContext::ResolvedPath resolveWithCtx(PluginContext *ctx, keel::StringRef userPath)
{
    if (ctx)
        return ctx->resolvePath(userPath);
    return FsContext::defaultNative().resolvePath(userPath);
}

inline Value resolveReadPathVal(PluginContext *ctx, const Value &fnameVal, keel::Allocator *mr)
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

// ── File I/O adapters for sys::entry* ─────────────────────────────────────────
void io_fopen(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
Value io_fclose(const Value &fid, PluginContext *ctx, keel::Allocator *mr);
Value io_fgetl(const Value &fid, PluginContext *ctx, keel::Allocator *mr);
Value io_fgets(const Value &fid, const Value &nchar, PluginContext *ctx, keel::Allocator *mr);
Value io_feof(const Value &fid, PluginContext *ctx, keel::Allocator *mr);
void io_ferror(const Value &fid, const Value &opt, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
Value io_ftell(const Value &fid, PluginContext *ctx, keel::Allocator *mr);
Value io_fseek(const Value &fid, const Value &offset, const Value &origin, PluginContext *ctx, keel::Allocator *mr);
void io_frewind(const Value &fid, PluginContext *ctx, keel::Allocator *mr);
void io_fread(const Value &fid, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
Value io_fwrite(const Value &fid, const Value &data, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);

// ── CSV, Text, and Matrix File Shared Helpers ─────────────────────────────────
keel::String slurpFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef fnName);
void spitFileLocal(const FsContext &fs, keel::StringRef filename, keel::StringRef content,
                   keel::StringRef fnName, bool appendMode = false);
Value readMatrixCsvValue(keel::StringRef content, const keel::csv::MatrixReadOptions &opts,
                         keel::StringRef fnName, keel::Allocator *mr);

// ── CSV / Text adapters for sys::entry* ───────────────────────────────────────
Value io_csvread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_dlmread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_fileread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_readlines(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_writelines(const Value &lines, const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_readmatrix(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_writematrix(const Value &m, const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_type(const Value &filename, PluginContext *ctx, keel::Allocator *mr);

// ── Paths & FS adapters for sys::entry* ───────────────────────────────────────
Value io_filesep(keel::Allocator *mr);
Value io_fullfile(keel::ArrayRef<Value> opts, keel::Allocator *mr);
Value io_tempdir(PluginContext *ctx, keel::Allocator *mr);
Value io_tempname(const Value &unused, PluginContext *ctx, keel::Allocator *mr);
Value io_genpath(const Value &dir, PluginContext *ctx, keel::Allocator *mr);
Value io_pwd(PluginContext *ctx, keel::Allocator *mr);
void io_cd(const Value &dir, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_mkdir(const Value &first, const Value &second, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_rmdir(const Value &dir, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_dir(const Value &target, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_ls(const Value &target, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
Value io_isfile(const Value &path, PluginContext *ctx, keel::Allocator *mr);
Value io_isfolder(const Value &path, PluginContext *ctx, keel::Allocator *mr);
Value io_pathsep(keel::Allocator *mr);

// ── Print / Scan adapters for sys::entry* ─────────────────────────────────────
void io_disp(const Value &v, PluginContext *ctx, keel::Allocator *mr);
void io_display(const Value &v, const Value &name, PluginContext *ctx, keel::Allocator *mr);
void io_fscanf(const Value &fid, const Value &fmt, const Value &sz, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── Web / Archive adapters for sys::entry* ────────────────────────────────────
Value io_weboptions(keel::ArrayRef<Value> opts, keel::Allocator *mr);
Value io_websave(const Value &filename, const Value &url, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_web(const Value &url, PluginContext *ctx, keel::Allocator *mr);
void io_zip(const Value &zipfile, const Value &files, const Value &rootfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_unzip(const Value &zipfile, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_gzip(const Value &files, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_gunzip(const Value &files, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── Table I/O adapters for sys::entry* ────────────────────────────────────────
Value io_detectImportOptions(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_setvaropts(const Value &optsIn, keel::ArrayRef<Value> opts, keel::Allocator *mr);
Value io_readtable(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_writetable(const Value &tbl, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_xlsread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── Sub-registrars for CallContext / Runtime I/O ──────────────────────────────
void registerRuntimeIo(PluginContext &ctx);     // fprintf, save, load
bool inspectMatFile(const FsContext::ResolvedPath &rp,
                    keel::Array<sys::MatVarInfo> &outVars,
                    keel::Allocator *mr);
keel::matfile::MatArray sparseToMatArray(const Value &v, keel::Allocator *alloc);
Value matArrayToSparseValue(const keel::matfile::MatArray &arr, keel::usize nrows,
                             keel::usize ncols, keel::Allocator *mr);

} // namespace numkit::io::detail
