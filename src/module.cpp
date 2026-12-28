// src/module.cpp
#include <numkit/io.hpp>

#include "io_internal.hpp"

#include <numkit/sys/bind.hpp>

namespace numkit::io {

namespace {

using FilepartsFn = void (*)(const Value &, keel::MutArrayRef<Value>, keel::Allocator *);
using UrlreadFn = void (*)(const Value &, keel::ArrayRef<Value>, keel::MutArrayRef<Value>, keel::Allocator *);
using TextreadFn = void (*)(const Value &, const Value &, keel::ArrayRef<Value>, PluginContext *,
                            keel::MutArrayRef<Value>, keel::Allocator *);

constexpr BuiltinEntry kFileIoEntries[] = {
    sys::entry<"fopen", &detail::io_fopen, 1u, 4u>(),
    sys::entry<"fclose", &detail::io_fclose>(),
    sys::entry<"fgetl", &detail::io_fgetl>(),
    sys::entry<"fgets", &detail::io_fgets, 1u>(),
    sys::entry<"feof", &detail::io_feof>(),
    sys::entry<"ferror", &detail::io_ferror, 1u, 2u>(),
    sys::entry<"ftell", &detail::io_ftell>(),
    sys::entry<"fseek", &detail::io_fseek, 2u>(),
    sys::entry<"frewind", &detail::io_frewind>(),
    sys::entry<"fread", &detail::io_fread, 1u, 2u>(),
    sys::entry<"fwrite", &detail::io_fwrite, 2u>(),
};

constexpr BuiltinEntry kTextEntries[] = {
    sys::entry<"csvread", &detail::io_csvread, 1u>(),
    sys::entry<"csvwrite", &detail::io_csvwrite, 2u>(),
    sys::entry<"dlmread", &detail::io_dlmread, 1u>(),
    sys::entry<"dlmwrite", &detail::io_dlmwrite, 2u>(),
    sys::entry<"fileread", &detail::io_fileread, 1u>(),
    sys::entry<"readlines", &detail::io_readlines, 1u>(),
    sys::entry<"writelines", &detail::io_writelines, 2u>(),
    sys::entry<"readmatrix", &detail::io_readmatrix, 1u>(),
    sys::entry<"writematrix", &detail::io_writematrix, 2u>(),
    sys::entry<"type", &detail::io_type>(),
};

constexpr BuiltinEntry kPathEntries[] = {
    sys::entry<"filesep", &detail::io_filesep>(),
    sys::entry<"fullfile", &detail::io_fullfile, 0u>(),
    sys::entry<"fileparts", static_cast<FilepartsFn>(&fileparts), 1u, 3u>(),
    sys::entry<"tempdir", &detail::io_tempdir>(),
    sys::entry<"tempname", &detail::io_tempname, 0u>(),
    sys::entry<"genpath", &detail::io_genpath, 0u>(),
    sys::entry<"pathsep", &detail::io_pathsep>(),
};

constexpr BuiltinEntry kFsGeneralEntries[] = {
    sys::entry<"pwd", &detail::io_pwd>(),
    sys::entryMultiCtx<"cd", 0u, 1u, 1u, &detail::io_cd, true>(),
    sys::entryMultiCtx<"mkdir", 1u, 2u, 3u, &detail::io_mkdir, true>(),
    sys::entryMultiOptsCtx<"rmdir", 1u, 1u, 3u, &detail::io_rmdir, true>(),
    sys::entryMultiCtx<"dir", 0u, 1u, 1u, &detail::io_dir, true>(),
    sys::entryMultiCtx<"ls", 0u, 1u, 1u, &detail::io_ls, true>(),
    sys::entry<"isfile", &detail::io_isfile>(),
    sys::entry<"isfolder", &detail::io_isfolder>(),
};

constexpr BuiltinEntry kPrintScanEntries[] = {
    sys::entry<"disp", &detail::io_disp>(),
    sys::entry<"display", &detail::io_display, 1u>(),
    sys::entry<"fscanf", &detail::io_fscanf, 2u, 2u>(),
    sys::entry<"textscan", &detail::io_textscan, 2u, 2u>(),
    sys::entry<"textread", static_cast<TextreadFn>(&textread), 1u, 64u>(),
};

constexpr BuiltinEntry kJsonWebArchiveEntries[] = {
    sys::entry<"jsonencode", &jsonencode, 1u>(),
    sys::entry<"jsondecode", &jsondecode, 1u>(),
    sys::entry<"weboptions", &detail::io_weboptions, 0u>(),
    sys::entry<"urlread", static_cast<UrlreadFn>(&urlread), 1u, 2u>(),
    sys::entry<"webread", &webread, 1u>(),
    sys::entry<"websave", &detail::io_websave, 2u>(),
    sys::entry<"web", &detail::io_web, 0u>(),
    sys::entry<"zip", &detail::io_zip, 2u, 1u>(),
    sys::entry<"unzip", &detail::io_unzip, 1u, 1u>(),
    sys::entry<"gzip", &detail::io_gzip, 1u, 1u>(),
    sys::entry<"gunzip", &detail::io_gunzip, 1u, 1u>(),
};

constexpr BuiltinEntry kTableEntries[] = {
    sys::entry<"detectImportOptions", &detail::io_detectImportOptions, 1u>(),
    sys::entry<"setvaropts", &detail::io_setvaropts, 3u>(),
    sys::entry<"readtable", &detail::io_readtable, 1u>(),
    sys::entry<"writetable", &detail::io_writetable, 1u>(),
    sys::entry<"xlsread", &detail::io_xlsread, 1u, 3u>(),
};

constexpr HelpItem kIoHelp[] = {
    {"fopen", "FID = fopen(FILENAME, PERMISSION)", "Open file for reading or writing"},
    {"fclose", "fclose(FID)", "Close open file(s)"},
    {"fread", "[A, COUNT] = fread(FID, SIZE, PRECISION)", "Read binary data from file"},
    {"fwrite", "COUNT = fwrite(FID, A, PRECISION)", "Write binary data to file"},
    {"fprintf", "fprintf([FID], FORMAT, ...)", "Write formatted data to file or stdout"},
    {"fscanf", "[A, COUNT] = fscanf(FID, FORMAT, [SIZE])", "Read formatted data from file"},
    {"fgetl", "fgetl(FID)", "Read line from file without newline"},
    {"fgets", "fgets(FID)", "Read line from file keeping newline"},
    {"fseek", "fseek(FID, OFFSET, ORIGIN)", "Set file position indicator"},
    {"ftell", "ftell(FID)", "Get current position in file"},
    {"feof", "feof(FID)", "Test for end-of-file"},
    {"frewind", "frewind(FID)", "Rewind file pointer"},
    {"fileread", "fileread(FILENAME)", "Read entire file into text"},
    {"readlines", "readlines(FILENAME)", "Read lines of text file"},
    {"writelines", "writelines(LINES, FILENAME)", "Write text lines to file"},
    {"readmatrix", "readmatrix(FILENAME)", "Read numeric matrix from file"},
    {"writematrix", "writematrix(M, FILENAME)", "Write numeric matrix to file"},
    {"readtable", "readtable(FILENAME)", "Read table from CSV or spreadsheet"},
    {"writetable", "writetable(T, FILENAME)", "Write table to file"},
    {"save", "save(FILENAME, VAR1, ...)", "Save workspace variables to .mat or ASCII file"},
    {"load", "load(FILENAME, VAR1, ...)", "Load variables from .mat or ASCII file"},
    {"jsonencode", "jsonencode(VALUE)", "Encode value as JSON text"},
    {"jsondecode", "jsondecode(TEXT)", "Decode JSON text into value"},
    {"tempname", "tempname()", "Unique temporary filename"},
    {"tempdir", "tempdir()", "System temporary directory"},
};

} // namespace

void install(PluginContext &ctx)
{
    ctx.registerFunctions("io.file_io", keel::ArrayRef<BuiltinEntry>(kFileIoEntries));
    ctx.registerFunctions("io.text", keel::ArrayRef<BuiltinEntry>(kTextEntries));
    ctx.registerFunctions("io.paths", keel::ArrayRef<BuiltinEntry>(kPathEntries));

    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kFileIoEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kTextEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kPathEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kFsGeneralEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kPrintScanEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kJsonWebArchiveEntries), ExportScope::CoreBuiltin);
    ctx.registerFunctions("io", keel::ArrayRef<BuiltinEntry>(kTableEntries), ExportScope::CoreBuiltin);

    ctx.registerMatFileInspector(&detail::inspectMatFile);
    ctx.registerHelpTopic("iofun", "File input and output, workspace persistence.",
                          false, keel::ArrayRef<HelpItem>(kIoHelp));

    detail::registerRuntimeIo(ctx);
}

} // namespace numkit::io
