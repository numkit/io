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

#include <numkit/io.hpp>
#include <numkit/sys/fs_context.hpp>
#include <numkit/sys/plugin.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/value.hpp>

namespace numkit::io::detail {

inline const FsContext &effectiveFs(const FsContext *fs)
{
    return fs ? *fs : FsContext::defaultNative();
}

inline FsContext &requireMutFs(FsContext *fs, const char *fnName)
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

inline keel::String requireTextArg(const Value &v, const char *msg, const char *fn, const char *id)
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

inline keel::String makeValidIdStr(keel::StringRef raw, keel::Allocator *alloc = nullptr)
{
    keel::usize a = 0u, b = raw.size();
    while (a < b && keel::is_ascii_space(raw[a])) ++a;
    while (b > a && keel::is_ascii_space(raw[b - 1u])) --b;
    keel::String s(alloc);
    s.reserve(b - a + 1u);
    for (keel::usize i = a; i < b; ++i) {
        const keel::u8 ch = keel::as<keel::u8>(raw[i]);
        if (keel::is_ascii_alnum(ch) || ch == '_')
            s.push_back(keel::as<char>(ch));
        else
            s.push_back('_');
    }
    if (s.empty() || !keel::is_ascii_alpha(s[0])) {
        keel::String prefixed(alloc);
        prefixed.reserve(s.size() + 1u);
        prefixed.push_back('x');
        prefixed.append(s.as_ref());
        return prefixed;
    }
    return s;
}

inline FsContext::ResolvedPath resolveWithCtx(PluginContext *ctx, keel::StringRef userPath)
{
    if (ctx)
        return ctx->resolvePath(userPath);
    return FsContext::defaultNative().resolvePath(userPath);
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

// ── CSV / Text adapters for sys::entry* ───────────────────────────────────────
Value io_csvread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_dlmread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_fileread(const Value &filename, PluginContext *ctx, keel::Allocator *mr);
Value io_readlines(const Value &filename, PluginContext *ctx, keel::Allocator *mr);
void io_writelines(const Value &lines, const Value &filename, PluginContext *ctx, keel::Allocator *mr);
Value io_readmatrix(const Value &filename, PluginContext *ctx, keel::Allocator *mr);
void io_writematrix(const Value &m, const Value &filename, PluginContext *ctx, keel::Allocator *mr);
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
void io_rmdir(const Value &dir, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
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
void io_sscanf(const Value &str, const Value &fmt, keel::ArrayRef<Value> opts, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── Web / Archive adapters for sys::entry* ────────────────────────────────────
Value io_weboptions(keel::ArrayRef<Value> opts, keel::Allocator *mr);
Value io_websave(const Value &filename, const Value &url, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_web(const Value &url, PluginContext *ctx, keel::Allocator *mr);
void io_zip(const Value &zipfile, const Value &files, const Value &rootfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_unzip(const Value &zipfile, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_gzip(const Value &files, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
void io_gunzip(const Value &files, const Value &outfolder, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── Table I/O adapters for sys::entry* ────────────────────────────────────────
struct GridCell {
    bool present = false;
    bool isStr = false;
    keel::String text;
};

keel::Array<keel::Array<GridCell>> parseXlsBiff8Grid(
    keel::StringRef bytes, keel::StringRef sheetSpec, keel::i32 sheetNumSpec);

void io_makeValidNameMulti(const Value &in, keel::ArrayRef<Value> opts, keel::MutArrayRef<Value> outs, keel::Allocator *mr);
Value io_detectImportOptions(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_setvaropts(const Value &optsIn, keel::ArrayRef<Value> opts, keel::Allocator *mr);
Value io_readtable(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_writetable(const Value &tbl, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_xlsread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr);

// ── High-level HDF5 adapters for sys::entry* ──────────────────────────────────
Value io_h5info(const Value &filename, const Value &location, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_h5disp(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_h5create(const Value &filename, const Value &dset, const Value &sz, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_h5read(const Value &filename, const Value &dset, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_h5write(const Value &filename, const Value &dset, const Value &data, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
Value io_h5readatt(const Value &filename, const Value &location, const Value &attname, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);
void io_h5writeatt(const Value &filename, const Value &location, const Value &attname, const Value &attval, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr);

// ── Sub-registrars for CallContext / Class / Low-level HDF5 ───────────────────
void registerRuntimeIo(PluginContext &ctx);     // fprintf, save, load
void registerJavaSecurity(PluginContext &ctx);  // java.security.MessageDigest
void registerHdf5LowLevel(PluginContext &ctx);  // H5ML.id + H5* low-level

} // namespace numkit::io::detail
