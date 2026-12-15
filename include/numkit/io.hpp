/// @file io.hpp
/// @defgroup group_io Input/Output, File Formats, Web, Archives, and Tables
/// @brief Low-level and high-level file I/O, CSV/delimited text, paths, filesystem commands, JSON, HTTP web client, ZIP/GZIP archives, MAT-file persistence, and tabular/spreadsheet I/O.
#pragma once

#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/sys/fs_context.hpp>
#include <numkit/value/value.hpp>
#include <numkit/value/value_out.hpp>

#ifndef NUMKIT_IO_API
#  if defined(_WIN32) || defined(__CYGWIN__)
#    if defined(NUMKIT_IO_EXPORTS)
#      define NUMKIT_IO_API __declspec(dllexport)
#    elif defined(NUMKIT_IO_STATIC)
#      define NUMKIT_IO_API
#    else
#      define NUMKIT_IO_API __declspec(dllimport)
#    endif
#  else
#    if defined(__GNUC__) && __GNUC__ >= 4
#      define NUMKIT_IO_API __attribute__((visibility("default")))
#    else
#      define NUMKIT_IO_API
#    endif
#  endif
#endif

namespace numkit {
class PluginContext;
} // namespace numkit

namespace numkit::io {

/// @addtogroup group_io
/// @{

/// @brief Register all I/O, format, web, archive, persistence, and table builtins into \p ctx.
/// @param ctx  Target plugin context receiving the I/O entries.
NUMKIT_IO_API void install(PluginContext &ctx);

// ── File I/O ──────────────────────────────────────────────────────────────────

/// @brief Open a file or query open file identifiers (`[fid, errmsg] = fopen(filename[, permission[, machineformat]])`).
/// @param filename  File path or `'all'` to query open identifiers.
/// @param opts      Optional permission and machine-format arguments.
/// @param fs        Filesystem session (`nullptr` is invalid for opening files).
/// @param outs      Output slice (`[fid]` or `[fid, errmsg]`).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void fopen(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  File path or `'all'`.
/// @param opts      Optional permission and machine-format arguments.
/// @param fs        Filesystem session.
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Opened file identifier `fid` (or `-1` on failure).
[[nodiscard]] inline Value fopen(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; fopen(filename, opts, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref fopen returning `[fid]` or `[fid, errmsg]`.
/// @tparam N        Output arity in `[1, 2]`.
/// @param filename  File path or `'all'`.
/// @param opts      Optional permission and machine-format arguments.
/// @param fs        Filesystem session.
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Structured tuple `{fid[, errmsg]}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> fopen(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; fopen(filename, opts, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Close one file or all open files (`status = fclose(fid)` or `fclose('all')`).
/// @param fid  Numeric file identifier or `'all'`.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     `0` on success, `-1` on failure.
[[nodiscard]] NUMKIT_IO_API Value fclose(const Value &fid, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read one line without trailing newline (`line = fgetl(fid)`).
/// @param fid  Open readable file identifier.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Line character array, or `-1` on end of file.
[[nodiscard]] NUMKIT_IO_API Value fgetl(const Value &fid, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read one line including trailing newline (`line = fgets(fid[, nchar])`).
/// @param fid    Open readable file identifier.
/// @param nchar  Optional maximum character count to read.
/// @param fs     Filesystem session.
/// @param mr     Memory resource for output allocation (`nullptr` for process default).
/// @return       Line character array, or `-1` on end of file.
[[nodiscard]] NUMKIT_IO_API Value fgets(const Value &fid, const Value &nchar = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Test for end-of-file on an open file identifier (`tf = feof(fid)`).
/// @param fid  Open file identifier.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Logical scalar `true` when at end of file.
[[nodiscard]] NUMKIT_IO_API Value feof(const Value &fid, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Query last I/O error on an open file (`[msg, errnum] = ferror(fid[, 'clear'])`).
/// @param fid   Open file identifier.
/// @param opt   Optional `'clear'` flag to reset stored error state.
/// @param fs    Filesystem session.
/// @param outs  Output slice (`[msg]` or `[msg, errnum]`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void ferror(const Value &fid, const Value &opt, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param fid  Open file identifier.
/// @param opt  Optional `'clear'` flag.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Error message string.
[[nodiscard]] inline Value ferror(const Value &fid, const Value &opt = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; ferror(fid, opt, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref ferror returning `[msg]` or `[msg, errnum]`.
/// @tparam N   Output arity in `[1, 2]`.
/// @param fid  Open file identifier.
/// @param opt  Optional `'clear'` flag.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Structured tuple `{msg[, errnum]}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> ferror(const Value &fid, const Value &opt = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; ferror(fid, opt, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Return current byte position in an open file (`pos = ftell(fid)`).
/// @param fid  Open file identifier.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Byte offset from beginning of file, or `-1` on invalid identifier.
[[nodiscard]] NUMKIT_IO_API Value ftell(const Value &fid, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Move file position indicator (`status = fseek(fid, offset, origin)`).
/// @param fid     Open readable file identifier.
/// @param offset  Byte offset relative to \p origin.
/// @param origin  Origin (`'bof'`, `'cof'`, `'eof'`, or `-1`, `0`, `1`).
/// @param fs      Filesystem session.
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
/// @return        `0` on success, `-1` on failure.
[[nodiscard]] NUMKIT_IO_API Value fseek(const Value &fid, const Value &offset, const Value &origin = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Rewind file position indicator to the beginning (`frewind(fid)`).
/// @param fid  Open readable file identifier.
/// @param fs   Filesystem session.
/// @param mr   Memory resource for error allocation (`nullptr` for process default).
NUMKIT_IO_API void frewind(const Value &fid, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read binary data from an open file (`[A, count] = fread(fid[, size[, precision[, skip[, machineformat]]]])`).
/// @param fid   Open readable file identifier.
/// @param opts  Optional size, precision, skip, and machineformat arguments.
/// @param fs    Filesystem session.
/// @param outs  Output slice (`[A]` or `[A, count]`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void fread(const Value &fid, keel::ArrayRef<Value> opts, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param fid   Open readable file identifier.
/// @param opts  Optional size, precision, skip, and machineformat arguments.
/// @param fs    Filesystem session.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Read data array `A`.
[[nodiscard]] inline Value fread(const Value &fid, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; fread(fid, opts, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref fread returning `[A]` or `[A, count]`.
/// @tparam N    Output arity in `[1, 2]`.
/// @param fid   Open readable file identifier.
/// @param opts  Optional size, precision, skip, and machineformat arguments.
/// @param fs    Filesystem session.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{A[, count]}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> fread(const Value &fid, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; fread(fid, opts, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Write binary data to an open file (`count = fwrite(fid, A[, precision[, machineformat]])`).
/// @param fid   Open writable file identifier.
/// @param data  Numeric, logical, or character array to write.
/// @param opts  Optional precision and machineformat arguments.
/// @param fs    Filesystem session.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Number of elements written.
[[nodiscard]] NUMKIT_IO_API Value fwrite(const Value &fid, const Value &data, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

// ── Formatted Text & Console I/O ──────────────────────────────────────────────

/// @brief Display a value to the plugin output sink (`disp(v)`).
/// @param v    Value to display.
/// @param ctx  Active plugin context providing output and class metadata (`nullptr` omits sink).
/// @param mr   Memory resource (`nullptr` for default).
NUMKIT_IO_API void disp(const Value &v, PluginContext *ctx = nullptr, keel::Allocator *mr = nullptr);

/// @brief Display a named value to the plugin output sink (`display(v[, name])`).
/// @param v     Value to display.
/// @param name  Optional variable name label (defaults to `"ans"`).
/// @param ctx   Active plugin context providing output and class metadata (`nullptr` omits sink).
/// @param mr    Memory resource (`nullptr` for default).
NUMKIT_IO_API void display(const Value &v, const Value &name = Value(), PluginContext *ctx = nullptr, keel::Allocator *mr = nullptr);

/// @brief Format and write text to stdout/stderr or an open file (`count = fprintf([fid, ]format, ...)`).
/// @param first  File identifier scalar or format string.
/// @param opts   Format string (if \p first is fid) and formatting arguments.
/// @param ctx    Active plugin context providing output sink and `FsContext`.
/// @param mr     Memory resource for output allocation (`nullptr` for process default).
/// @return       Number of bytes written.
[[nodiscard]] NUMKIT_IO_API Value fprintf(const Value &first, keel::ArrayRef<Value> opts = {}, PluginContext *ctx = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read formatted data from an open file (`[A, count] = fscanf(fid, fmt[, size])`).
/// @param fid   Open readable file identifier.
/// @param fmt   Format specification string.
/// @param sz    Optional read size (`n`, `Inf`, or `[m n]`).
/// @param fs    Filesystem session.
/// @param outs  Output slice (`[A]` or `[A, count]`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void fscanf(const Value &fid, const Value &fmt, const Value &sz, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param fid  Open readable file identifier.
/// @param fmt  Format specification string.
/// @param sz   Optional read size (`n`, `Inf`, or `[m n]`).
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Parsed value array `A`.
[[nodiscard]] inline Value fscanf(const Value &fid, const Value &fmt, const Value &sz = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; fscanf(fid, fmt, sz, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref fscanf returning `[A]` or `[A, count]`.
/// @tparam N   Output arity in `[1, 2]`.
/// @param fid  Open readable file identifier.
/// @param fmt  Format specification string.
/// @param sz   Optional read size (`n`, `Inf`, or `[m n]`).
/// @param fs   Filesystem session.
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Structured tuple `{A[, count]}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> fscanf(const Value &fid, const Value &fmt, const Value &sz = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; fscanf(fid, fmt, sz, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Read formatted columns from a file identifier or text string (`C = textscan(src, fmt[, N][, Name, Value...])`).
/// @param src   Open file identifier or text value.
/// @param fmt   Format specification string.
/// @param opts  Optional repeat count `N` and Name-Value options.
/// @param fs    Filesystem session (required when \p src is a fid).
/// @param outs  Output slice receiving `{C}`.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param src   Open file identifier or text value.
/// @param fmt   Format specification string.
/// @param opts  Optional repeat count `N` and Name-Value options.
/// @param fs    Filesystem session.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Cell array of scanned columns.
[[nodiscard]] inline Value textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; textscan(src, fmt, opts, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref textscan returning `[C]`.
/// @tparam N    Output arity (`1`).
/// @param src   Open file identifier or text value.
/// @param fmt   Format specification string.
/// @param opts  Optional repeat count `N` and Name-Value options.
/// @param fs    Filesystem session.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{C}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> textscan(const Value &src, const Value &fmt, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; textscan(src, fmt, opts, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Read formatted columns from a text file into separate output arrays (`[A, B, ...] = textread(filename, fmt, ...)`).
/// @param filename  Path to input text file.
/// @param fmt       Optional format specification (defaults to `"%f"` when unset).
/// @param opts      Optional repeat count and Name-Value options forwarded to @ref textscan.
/// @param ctx       Active plugin context for path resolution.
/// @param outs      Output slice receiving up to `N` scanned columns.
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void textread(const Value &filename, const Value &fmt, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  Path to input text file.
/// @param fmt       Optional format specification.
/// @param opts      Optional repeat count and Name-Value options.
/// @param ctx       Active plugin context.
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          First scanned column.
[[nodiscard]] inline Value textread(const Value &filename, const Value &fmt = Value(), keel::ArrayRef<Value> opts = {}, PluginContext *ctx = nullptr, keel::Allocator *mr = nullptr) {
    Value out; textread(filename, fmt, opts, ctx, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref textread returning `[col1, ..., colN]`.
/// @tparam N        Output arity in `[1, 64]`.
/// @param filename  Path to input text file.
/// @param fmt       Optional format specification.
/// @param opts      Optional repeat count and Name-Value options.
/// @param ctx       Active plugin context.
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Structured tuple of scanned columns.
template <keel::usize N> requires (N >= 1u && N <= 64u)
[[nodiscard]] inline ValueOut<N> textread(const Value &filename, const Value &fmt = Value(), keel::ArrayRef<Value> opts = {}, PluginContext *ctx = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; textread(filename, fmt, opts, ctx, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

// ── CSV, Delimited Text, and Modern Text File I/O ─────────────────────────────

/// @brief Parse CSV text into a numeric DOUBLE matrix without VFS (`csvreadFromString(content)`).
/// @param content  CSV text content.
/// @param mr       Memory resource for output allocation (`nullptr` for process default).
/// @return         DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value csvreadFromString(keel::StringRef content, keel::Allocator *mr = nullptr);

/// @brief Parse CSV text skipping leading rows and columns (`csvreadFromString(content, skipRows, skipCols)`).
/// @param content   CSV text content.
/// @param skipRows  Number of leading rows to skip (`0`-based).
/// @param skipCols  Number of leading columns to skip (`0`-based).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value csvreadFromString(keel::StringRef content, keel::usize skipRows, keel::usize skipCols, keel::Allocator *mr = nullptr);

/// @brief Serialize a numeric matrix to CSV text (`csvwriteToString(M[, offR, offC])`).
/// @param M     Numeric or logical matrix to serialize.
/// @param offR  Number of leading blank rows.
/// @param offC  Number of leading blank columns.
/// @param mr    Memory resource for string allocation (`nullptr` for process default).
/// @return      Serialized CSV string.
[[nodiscard]] NUMKIT_IO_API keel::String csvwriteToString(const Value &M, keel::usize offR = 0u, keel::usize offC = 0u, keel::Allocator *mr = nullptr);

/// @brief Parse delimited text into a numeric DOUBLE matrix, skipping a leading header row (`readmatrixFromString(content)`).
/// @param content  Delimited text content.
/// @param mr       Memory resource for output allocation (`nullptr` for process default).
/// @return         DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value readmatrixFromString(keel::StringRef content, keel::Allocator *mr = nullptr);

/// @brief Serialize a numeric matrix to CSV text with integer-valued doubles printed cleanly (`writematrixToString(m)`).
/// @param m   Numeric (non-complex, up to 2-D) matrix.
/// @param mr  Memory resource for string allocation (`nullptr` for process default).
/// @return    CSV text with trailing newline.
[[nodiscard]] NUMKIT_IO_API keel::String writematrixToString(const Value &m, keel::Allocator *mr = nullptr);

/// @brief Read a numeric CSV file (`M = csvread(filename[, R0, C0[, range]])`).
/// @param filename  CSV filename (`.csv` appended when no extension).
/// @param opts      Optional `(R0, C0[, [R1 C1 R2 C2]])`.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value csvread(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Write a numeric matrix to a CSV file (`csvwrite(filename, M[, R0, C0])`).
/// @param filename  Output CSV filename.
/// @param M         Matrix to write.
/// @param opts      Optional `(R0, C0)` row/column offsets.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void csvwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read an ASCII-delimited numeric file (`M = dlmread(filename[, delimiter[, R1, C1[, range]]])`).
/// @param filename  Input text filename.
/// @param opts      Optional delimiter, row/col origin, and range arguments.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value dlmread(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Write a numeric matrix to a delimited text file (`dlmwrite(filename, M[, ...])`).
/// @param filename  Output filename.
/// @param M         Matrix to write.
/// @param opts      Optional delimiter/offset arguments.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void dlmwrite(const Value &filename, const Value &M, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read an entire file into a CHAR row vector (`s = fileread(filename[, 'Encoding', enc])`).
/// @param filename  Path to file.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          `1 x N` CHAR vector (`0 x 0` when empty).
[[nodiscard]] NUMKIT_IO_API Value fileread(keel::StringRef filename, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  Path to file.
/// @param opts      Optional Name-Value pairs (`'Encoding'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          `1 x N` CHAR vector (`0 x 0` when empty).
[[nodiscard]] NUMKIT_IO_API Value fileread(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read a text file into an `N x 1` STRING column array (`L = readlines(filename)`).
/// @param filename  Path to file.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          STRING column array.
[[nodiscard]] NUMKIT_IO_API Value readlines(keel::StringRef filename, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  Path to file.
/// @param opts      Name-Value options (`'EmptyLineRule'`, `'WhitespaceRule'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          STRING column array.
[[nodiscard]] NUMKIT_IO_API Value readlines(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Write text lines to a file (`writelines(lines, filename)`).
/// @param lines     STRING array, CHAR vector, or CELL of text items.
/// @param filename  Output path.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void writelines(const Value &lines, keel::StringRef filename, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param lines     STRING array, CHAR vector, or CELL of text items.
/// @param filename  Output path.
/// @param opts      Name-Value options (`'WriteMode'`, `'TrailingLineEndingRule'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void writelines(const Value &lines, keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read a numeric matrix from a delimited text file (`M = readmatrix(filename)`).
/// @param filename  Path to file.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value readmatrix(keel::StringRef filename, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  Path to file.
/// @param opts      Name-Value options (`'NumHeaderLines'`, `'Delimiter'`, `'CommentStyle'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          DOUBLE matrix.
[[nodiscard]] NUMKIT_IO_API Value readmatrix(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Write a numeric matrix as CSV (`writematrix(M, filename)`).
/// @param m         Numeric matrix to write.
/// @param filename  Output path.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void writematrix(const Value &m, keel::StringRef filename, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param m         Numeric matrix to write.
/// @param filename  Output path.
/// @param opts      Name-Value options (`'Delimiter'`, `'WriteMode'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void writematrix(const Value &m, keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Stream file content to a caller-provided output sink (`type(filename)`).
/// @param filename  Path to file.
/// @param out       Output sink receiving text chunks.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource (`nullptr` for process default).
NUMKIT_IO_API void type(keel::StringRef filename, keel::FunctionRef<void(keel::StringRef)> out, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

// ── Paths & Temp Locations ────────────────────────────────────────────────────

/// @brief Host path separator (`s = filesep()`).
/// @param mr  Memory resource for output allocation (`nullptr` for process default).
/// @return    `1 x 1` CHAR separator (`"\\"` on Windows, `"/"` elsewhere).
[[nodiscard]] NUMKIT_IO_API Value filesep(keel::Allocator *mr = nullptr);

/// @brief Concatenate path segments using the host path separator (`p = fullfile(parts)`).
/// @param parts  Owned path segment strings.
/// @param mr     Memory resource for output allocation (`nullptr` for process default).
/// @return       CHAR path.
[[nodiscard]] NUMKIT_IO_API Value fullfile(keel::ArrayRef<keel::String> parts, keel::Allocator *mr = nullptr);

/// @overload
/// @param parts  Non-owning path segment slices.
/// @param mr     Memory resource for output allocation (`nullptr` for process default).
/// @return       CHAR path.
[[nodiscard]] NUMKIT_IO_API Value fullfile(keel::ArrayRef<keel::StringRef> parts, keel::Allocator *mr = nullptr);

/// @brief Split a path into folder, base name, and extension (`[folder, name, ext] = fileparts(path)`).
/// @param path  Input path text Value.
/// @param outs  Output slice receiving `[folder]`, `[folder, name]`, or `[folder, name, ext]`.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void fileparts(const Value &path, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param path  Input path text Value.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Folder component as a CHAR row.
[[nodiscard]] inline Value fileparts(const Value &path, keel::Allocator *mr = nullptr) {
    Value out; fileparts(path, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref fileparts returning `[folder]`, `[folder, name]`, or `[folder, name, ext]`.
/// @tparam N    Output arity in `[1, 3]`.
/// @param path  Input path text Value.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{folder[, name[, ext]]}`.
template <keel::usize N> requires (N >= 1u && N <= 3u)
[[nodiscard]] inline ValueOut<N> fileparts(const Value &path, keel::Allocator *mr = nullptr) {
    Value buf[N]; fileparts(path, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Split a string slice path into folder, base name, and extension (`[folder, name, ext] = fileparts(path)`).
/// @param path  Input path string slice.
/// @param outs  Output slice receiving `[folder]`, `[folder, name]`, or `[folder, name, ext]`.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void fileparts(keel::StringRef path, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param path  Input path string slice.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Folder component as a CHAR row.
[[nodiscard]] inline Value fileparts(keel::StringRef path, keel::Allocator *mr = nullptr) {
    Value out; fileparts(path, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref fileparts over `keel::StringRef` returning `[folder, name, ext]`.
/// @tparam N    Output arity in `[1, 3]`.
/// @param path  Input path string slice.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{folder[, name[, ext]]}`.
template <keel::usize N> requires (N >= 1u && N <= 3u)
[[nodiscard]] inline ValueOut<N> fileparts(keel::StringRef path, keel::Allocator *mr = nullptr) {
    Value buf[N]; fileparts(path, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Return host or VFS temporary directory with trailing separator (`d = tempdir()`).
/// @param fs  Filesystem session (`nullptr` uses native default).
/// @param mr  Memory resource for output allocation (`nullptr` for process default).
/// @return    CHAR path.
[[nodiscard]] NUMKIT_IO_API Value tempdir(FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Return a unique temporary path inside @ref tempdir without creating the file (`p = tempname()`).
/// @param fs  Filesystem session (`nullptr` uses native default).
/// @param mr  Memory resource for output allocation (`nullptr` for process default).
/// @return    CHAR path.
[[nodiscard]] NUMKIT_IO_API Value tempname(FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @overload
/// @param dir  Parent folder path (`CHAR` or `STRING`).
/// @param fs   Filesystem session (`nullptr` uses native default).
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     CHAR path under \p dir.
[[nodiscard]] NUMKIT_IO_API Value tempname(const Value &dir, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Generate a semicolon-separated recursive directory path string (`p = genpath(dir)`).
/// @param dir  Root folder path.
/// @param fs   Filesystem session (`nullptr` uses native default).
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     CHAR path list.
[[nodiscard]] NUMKIT_IO_API Value genpath(keel::StringRef dir, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Host search-path list separator (`s = pathsep()`).
/// @param mr  Memory resource for output allocation (`nullptr` for process default).
/// @return    STRING scalar separator (`";"` on Windows, `":"` on POSIX).
[[nodiscard]] NUMKIT_IO_API Value pathsep(keel::Allocator *mr = nullptr);

/// @brief Return current working directory (`d = pwd()`).
/// @param fs  Filesystem session (`nullptr` uses native default).
/// @param mr  Memory resource for output allocation (`nullptr` for process default).
/// @return    Working directory path as a STRING scalar.
[[nodiscard]] NUMKIT_IO_API Value pwd(FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Query or change current working directory (`prev = cd([dir])`).
/// @param dir  Target directory path (or unset to query current working directory).
/// @param fs   Filesystem session (`nullptr` uses native default).
/// @param mr   Memory resource for output allocation (`nullptr` for process default).
/// @return     Previous (or current when \p dir is unset) working directory as a STRING scalar.
[[nodiscard]] NUMKIT_IO_API Value cd(const Value &dir = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Create a directory (`[status, msg, msgid] = mkdir([parent, ]folder)`).
/// @param first   Folder path, or parent folder when \p second is provided.
/// @param second  Optional child folder name relative to \p first.
/// @param fs      Filesystem session (`nullptr` uses native default).
/// @param outs    Output slice (`[status]`, `[status, msg]`, or `[status, msg, msgid]`).
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void mkdir(const Value &first, const Value &second, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param first   Folder path, or parent folder when \p second is provided.
/// @param second  Optional child folder name relative to \p first.
/// @param fs      Filesystem session (`nullptr` uses native default).
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
/// @return        Logical scalar `true` on success.
[[nodiscard]] inline Value mkdir(const Value &first, const Value &second = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; mkdir(first, second, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref mkdir returning `[status]`, `[status, msg]`, or `[status, msg, msgid]`.
/// @tparam N      Output arity in `[1, 3]`.
/// @param first   Folder path, or parent folder when \p second is provided.
/// @param second  Optional child folder name relative to \p first.
/// @param fs      Filesystem session (`nullptr` uses native default).
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
/// @return        Structured tuple `{status[, msg[, msgid]]}`.
template <keel::usize N> requires (N >= 1u && N <= 3u)
[[nodiscard]] inline ValueOut<N> mkdir(const Value &first, const Value &second = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; mkdir(first, second, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Remove a directory (`[status, msg, msgid] = rmdir(dir[, 's'])`).
/// @param dir   Directory path to remove.
/// @param opts  Optional `{'s'}` flag for recursive removal.
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param outs  Output slice (`[status]`, `[status, msg]`, or `[status, msg, msgid]`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void rmdir(const Value &dir, keel::ArrayRef<Value> opts, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param dir   Directory path to remove.
/// @param opts  Optional `{'s'}` flag for recursive removal.
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Logical scalar `true` on success.
[[nodiscard]] inline Value rmdir(const Value &dir, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; rmdir(dir, opts, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref rmdir returning `[status]`, `[status, msg]`, or `[status, msg, msgid]`.
/// @tparam N    Output arity in `[1, 3]`.
/// @param dir   Directory path to remove.
/// @param opts  Optional `{'s'}` flag for recursive removal.
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{status[, msg[, msgid]]}`.
template <keel::usize N> requires (N >= 1u && N <= 3u)
[[nodiscard]] inline ValueOut<N> rmdir(const Value &dir, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; rmdir(dir, opts, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief List folder contents as a struct array (`listing = dir([target])`).
/// @param target  Directory path, file path, or glob pattern (unset lists `"."`).
/// @param fs      Filesystem session (`nullptr` uses native default).
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
/// @return        Struct array with fields `name`, `folder`, `isdir`, `bytes`, `datenum`, and `date`.
[[nodiscard]] NUMKIT_IO_API Value dir(const Value &target = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Test whether path(s) refer to existing regular files (`tf = isfile(path)`).
/// @param path  Path string, char vector, string array, or cell array of paths.
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Logical scalar or array matching the shape of \p path.
[[nodiscard]] NUMKIT_IO_API Value isfile(const Value &path, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Test whether path(s) refer to existing directories (`tf = isfolder(path)`).
/// @param path  Path string, char vector, string array, or cell array of paths.
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Logical scalar or array matching the shape of \p path.
[[nodiscard]] NUMKIT_IO_API Value isfolder(const Value &path, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

// ── JSON ──────────────────────────────────────────────────────────────────────

/// @brief Encode a Value into a JSON character array (`s = jsonencode(v[, 'PrettyPrint', tf[, 'ConvertInfAndNaN', tf]])`).
/// @param v     Input Value to serialize as JSON.
/// @param opts  Optional Name-Value pairs (`'PrettyPrint'`, `'ConvertInfAndNaN'`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      CHAR row vector containing JSON text.
[[nodiscard]] NUMKIT_IO_API Value jsonencode(const Value &v, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr);

/// @brief Decode a JSON string into a Value (`val = jsondecode(text)`).
/// @param text  JSON text Value.
/// @param opts  Optional Name-Value decode options.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Decoded scalar, vector, matrix, struct, struct array, or cell array.
[[nodiscard]] NUMKIT_IO_API Value jsondecode(const Value &text, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr);

// ── Web Client ────────────────────────────────────────────────────────────────

/// @brief Construct an HTTP request options structure (`opts = weboptions(Name, Value, ...)`).
/// @param opts  Name-Value configuration pairs (`Timeout`, `UserAgent`, `ContentType`, `RequestMethod`, `HeaderFields`, etc.).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Options struct Value.
[[nodiscard]] NUMKIT_IO_API Value weboptions(keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr);

/// @brief Download URL content as text (`[str, status] = urlread(url[, method, params][, Name, Value...])`).
/// @param url   Target HTTP/HTTPS URL.
/// @param opts  Optional method (`'get'`/`'post'`), query cell, and options.
/// @param outs  Output slice (`[str]` or `[str, status]`).
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void urlread(const Value &url, keel::ArrayRef<Value> opts, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param url   Target HTTP/HTTPS URL.
/// @param opts  Optional method, query cell, and options.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Response body as CHAR vector.
[[nodiscard]] inline Value urlread(const Value &url, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr) {
    Value out; urlread(url, opts, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref urlread returning `[str]` or `[str, status]`.
/// @tparam N    Output arity in `[1, 2]`.
/// @param url   Target HTTP/HTTPS URL.
/// @param opts  Optional method, query cell, and options.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Structured tuple `{str[, status]}`.
template <keel::usize N> requires (N >= 1u && N <= 2u)
[[nodiscard]] inline ValueOut<N> urlread(const Value &url, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr) {
    Value buf[N]; urlread(url, opts, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Read RESTful web service content and auto-decode JSON (`data = webread(url[, Name, Value...][, options])`).
/// @param url   Target HTTP/HTTPS URL.
/// @param opts  Optional query Name-Value pairs and trailing @ref weboptions struct.
/// @param mr    Memory resource for output allocation (`nullptr` for process default).
/// @return      Decoded JSON Value, uint8 binary vector, or text.
[[nodiscard]] NUMKIT_IO_API Value webread(const Value &url, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr);

/// @brief Save content from a web service to a file (`outfilename = websave(filename, url[, Name, Value...][, options])`).
/// @param filename  Destination path.
/// @param url       Target HTTP/HTTPS URL.
/// @param opts      Optional query Name-Value pairs and trailing @ref weboptions struct.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Resolved output file path.
[[nodiscard]] NUMKIT_IO_API Value websave(const Value &filename, const Value &url, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

// ── Archives & Compression ────────────────────────────────────────────────────

/// @brief Compress files and folders into a ZIP archive (`entries = zip(zipfilename, filenames[, rootfolder])`).
/// @param zipfile     Output archive path (`.zip` appended when missing).
/// @param files       File path, string array, or cell array of paths (wildcards supported).
/// @param rootfolder  Optional base directory for relative archive paths.
/// @param fs          Filesystem session (`nullptr` uses native default).
/// @param outs        Output slice receiving `[entries]` cell array.
/// @param mr          Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void zip(const Value &zipfile, const Value &files, const Value &rootfolder, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param zipfile     Output archive path.
/// @param files       Input path(s).
/// @param rootfolder  Optional root folder.
/// @param fs          Filesystem session (`nullptr` uses native default).
/// @param mr          Memory resource for output allocation (`nullptr` for process default).
/// @return            Cell array of archived entry names.
[[nodiscard]] inline Value zip(const Value &zipfile, const Value &files, const Value &rootfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; zip(zipfile, files, rootfolder, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref zip returning `[entries]`.
/// @tparam N          Output arity (`1`).
/// @param zipfile     Output archive path.
/// @param files       Input path(s).
/// @param rootfolder  Optional root folder.
/// @param fs          Filesystem session (`nullptr` uses native default).
/// @param mr          Memory resource for output allocation (`nullptr` for process default).
/// @return            Structured tuple `{entries}`.
template <keel::usize N> requires (N == 1u)
[[nodiscard]] inline ValueOut<N> zip(const Value &zipfile, const Value &files, const Value &rootfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; zip(zipfile, files, rootfolder, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Extract files from a ZIP archive (`filenames = unzip(zipfilename[, outputfolder])`).
/// @param zipfile    Input ZIP archive path.
/// @param outfolder  Optional destination folder (defaults to `"."`).
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param outs       Output slice receiving `[filenames]` cell array.
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void unzip(const Value &zipfile, const Value &outfolder, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param zipfile    Input ZIP archive path.
/// @param outfolder  Optional destination folder.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Cell array of extracted file paths.
[[nodiscard]] inline Value unzip(const Value &zipfile, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; unzip(zipfile, outfolder, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref unzip returning `[filenames]`.
/// @tparam N         Output arity (`1`).
/// @param zipfile    Input ZIP archive path.
/// @param outfolder  Optional destination folder.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Structured tuple `{filenames}`.
template <keel::usize N> requires (N == 1u)
[[nodiscard]] inline ValueOut<N> unzip(const Value &zipfile, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; unzip(zipfile, outfolder, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Compress files using GZIP (`filenames = gzip(files[, outputfolder])`).
/// @param files      Input file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param outs       Output slice receiving `[filenames]` cell array.
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void gzip(const Value &files, const Value &outfolder, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param files      Input file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Cell array of created `.gz` paths.
[[nodiscard]] inline Value gzip(const Value &files, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; gzip(files, outfolder, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref gzip returning `[filenames]`.
/// @tparam N         Output arity (`1`).
/// @param files      Input file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Structured tuple `{filenames}`.
template <keel::usize N> requires (N == 1u)
[[nodiscard]] inline ValueOut<N> gzip(const Value &files, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; gzip(files, outfolder, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @brief Decompress GZIP files (`filenames = gunzip(files[, outputfolder])`).
/// @param files      Input `.gz` file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param outs       Output slice receiving `[filenames]` cell array.
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void gunzip(const Value &files, const Value &outfolder, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param files      Input `.gz` file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Cell array of decompressed file paths.
[[nodiscard]] inline Value gunzip(const Value &files, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; gunzip(files, outfolder, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref gunzip returning `[filenames]`.
/// @tparam N         Output arity (`1`).
/// @param files      Input `.gz` file/folder path(s).
/// @param outfolder  Optional destination directory.
/// @param fs         Filesystem session (`nullptr` uses native default).
/// @param mr         Memory resource for output allocation (`nullptr` for process default).
/// @return           Structured tuple `{filenames}`.
template <keel::usize N> requires (N == 1u)
[[nodiscard]] inline ValueOut<N> gunzip(const Value &files, const Value &outfolder = Value(), FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; gunzip(files, outfolder, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

// ── MAT-File Persistence ──────────────────────────────────────────────────────

/// @brief Save a scalar struct of named variables into a binary `.mat` file.
/// @param varsStruct     Scalar struct whose fields are serialized as variables.
/// @param filename       Destination `.mat` path.
/// @param matVersion     MAT format version (`4`, `5`, `6`, `7`, or `73`).
/// @param noCompression  Disable compression (`-nocompression`).
/// @param appendMode     Merge into existing `.mat` file when present (`-append`).
/// @param fs             Filesystem session (`nullptr` uses native default).
/// @param mr             Memory resource (`nullptr` for process default).
NUMKIT_IO_API void saveMat(const Value &varsStruct, keel::StringRef filename, keel::i32 matVersion = 5, bool noCompression = false, bool appendMode = false, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Load variables from a binary `.mat` file into a scalar struct.
/// @param filename  Source `.mat` path.
/// @param varnames  Optional subset of variable names to load (empty loads all).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Scalar struct mapping variable names to decoded Values.
[[nodiscard]] NUMKIT_IO_API Value loadMat(keel::StringRef filename, keel::ArrayRef<keel::StringRef> varnames = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

// ── Tabular & Spreadsheet I/O ─────────────────────────────────────────────────

/// @brief Detect import options from a CSV or spreadsheet file (`opts = detectImportOptions(filename[, Name, Value...])`).
/// @param filename  Input CSV, TSV, `.xls`, or `.xlsx` path.
/// @param opts      Optional Name-Value pairs (`'Sheet'`, `'VariableNamingRule'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Import options struct Value.
[[nodiscard]] NUMKIT_IO_API Value detectImportOptions(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Modify variable import options (`opts = setvaropts(optsIn, [vars, ]Name, Value, ...)`).
/// @param optsIn  Input import options struct from @ref detectImportOptions.
/// @param opts    Optional variable selector followed by Name-Value pairs (e.g. `'TreatAsMissing'`).
/// @param mr      Memory resource for output allocation (`nullptr` for process default).
/// @return        Updated import options struct Value.
[[nodiscard]] NUMKIT_IO_API Value setvaropts(const Value &optsIn, keel::ArrayRef<Value> opts = {}, keel::Allocator *mr = nullptr);

/// @brief Import a table from a delimited text or spreadsheet file (`T = readtable(filename[, opts][, Name, Value...])`).
/// @param filename  Input CSV, TSV, `.xls`, or `.xlsx` path.
/// @param opts      Optional import options struct and Name-Value pairs (`'Sheet'`, `'VariableNamingRule'`, `'ReadVariableNames'`, `'TreatAsMissing'`).
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Imported `table` object Value.
[[nodiscard]] NUMKIT_IO_API Value readtable(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Export a `table` object to a CSV or `.xlsx` file (`writetable(T[, filename])`).
/// @param tbl   Table object Value to export.
/// @param opts  Optional destination filename (defaults to `"table.txt"`).
/// @param fs    Filesystem session (`nullptr` uses native default).
/// @param mr    Memory resource (`nullptr` for process default).
NUMKIT_IO_API void writetable(const Value &tbl, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr);

/// @brief Read numeric, text, and raw cell data from a spreadsheet or CSV file (`[num, txt, raw] = xlsread(filename[, sheet])`).
/// @param filename  Input `.xls`, `.xlsx`, or delimited text path.
/// @param opts      Optional worksheet name or 1-based sheet index.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param outs      Output slice (`[num]`, `[num, txt]`, or `[num, txt, raw]`).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
NUMKIT_IO_API void xlsread(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr = nullptr);

/// @overload
/// @param filename  Input `.xls`, `.xlsx`, or delimited text path.
/// @param opts      Optional worksheet name or 1-based sheet index.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Numeric DOUBLE matrix `num`.
[[nodiscard]] inline Value xlsread(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value out; xlsread(filename, opts, fs, keel::MutArrayRef<Value>(&out, 1u), mr); return out;
}

/// @brief Typed multi-output @ref xlsread returning `[num]`, `[num, txt]`, or `[num, txt, raw]`.
/// @tparam N        Output arity in `[1, 3]`.
/// @param filename  Input `.xls`, `.xlsx`, or delimited text path.
/// @param opts      Optional worksheet name or 1-based sheet index.
/// @param fs        Filesystem session (`nullptr` uses native default).
/// @param mr        Memory resource for output allocation (`nullptr` for process default).
/// @return          Structured tuple `{num[, txt[, raw]]}`.
template <keel::usize N> requires (N >= 1u && N <= 3u)
[[nodiscard]] inline ValueOut<N> xlsread(const Value &filename, keel::ArrayRef<Value> opts = {}, FsContext *fs = nullptr, keel::Allocator *mr = nullptr) {
    Value buf[N]; xlsread(filename, opts, fs, keel::MutArrayRef<Value>(buf, N), mr); return moveValueOut<N>(buf);
}

/// @}

} // namespace numkit::io
