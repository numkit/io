// src/paths_fs.cpp
//
// Thin C++ API forwarding layer delegating path & filesystem primitives to numkit::os.

#include "io_internal.hpp"

#include <numkit/os.hpp>

namespace numkit::io {

Value filesep(keel::Allocator *mr) { return os::filesep(mr); }

Value fullfile(keel::ArrayRef<keel::String> parts, keel::Allocator *mr) { return os::fullfile(parts, mr); }

Value fullfile(keel::ArrayRef<keel::StringRef> parts, keel::Allocator *mr) { return os::fullfile(parts, mr); }

void fileparts(keel::StringRef path, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    os::fileparts(path, outs, mr);
}

void fileparts(const Value &path, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    os::fileparts(path, outs, mr);
}

Value tempdir(FsContext *fs, keel::Allocator *mr) { return os::tempdir(fs, mr); }

Value tempname(const Value &dir, FsContext *fs, keel::Allocator *mr) { return os::tempname(dir, fs, mr); }

Value tempname(FsContext *fs, keel::Allocator *mr) { return os::tempname(fs, mr); }

Value genpath(keel::StringRef dir, FsContext *fs, keel::Allocator *mr) { return os::genpath(dir, fs, mr); }

Value pathsep(keel::Allocator *mr) { return os::pathsep(mr); }

Value pwd(FsContext *fs, keel::Allocator *mr) { return os::pwd(fs, mr); }

Value cd(const Value &dir, FsContext *fs, keel::Allocator *mr) { return os::cd(dir, fs, mr); }

void mkdir(const Value &first, const Value &second, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    os::mkdir(first, second, fs, outs, mr);
}

void rmdir(const Value &dir, keel::ArrayRef<Value> opts, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    os::rmdir(dir, opts, fs, outs, mr);
}

Value dir(const Value &target, FsContext *fs, keel::Allocator *mr) { return os::dir(target, fs, mr); }

Value isfile(const Value &path, FsContext *fs, keel::Allocator *mr) { return os::isfile(path, fs, mr); }

Value isfolder(const Value &path, FsContext *fs, keel::Allocator *mr) { return os::isfolder(path, fs, mr); }

namespace detail {

Value io_filesep(keel::Allocator *mr) { return os::filesep(mr); }
Value io_pathsep(keel::Allocator *mr) { return os::pathsep(mr); }
Value io_tempdir(PluginContext *ctx, keel::Allocator *mr) { return os::tempdir(ctxFsMut(ctx), mr); }
Value io_tempname(const Value &dir, PluginContext *ctx, keel::Allocator *mr) { return os::tempname(dir, ctxFsMut(ctx), mr); }
Value io_genpath(const Value &dirVal, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String root = requireTextArg(
        dirVal, "genpath: requires a string directory name", "genpath", "nk:genpath:nargin");
    return os::genpath(root.as_ref(), ctxFsMut(ctx), mr);
}

Value io_fullfile(keel::ArrayRef<Value> opts, keel::Allocator *mr)
{
    return os::fullfile(opts, mr);
}

} // namespace detail

} // namespace numkit::io
