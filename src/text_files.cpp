// src/text_files.cpp
//
// Modern text & delimited matrix file I/O: fileread, readlines, writelines,
// readmatrix, writematrix, type.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/csv.h>
#include <keel/fs.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/string.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace {

Value charRow(keel::Allocator *mr, keel::StringRef s)
{
    auto v = Value::matrix(1u, s.size(), ValueType::CHAR, mr);
    for (keel::usize i = 0u; i < s.size(); ++i)
        v.dataMut<char>()[i] = s[i];
    return v;
}

keel::Array<keel::StringRef> splitLines(keel::StringRef content, keel::Allocator *alloc)
{
    keel::Array<keel::StringRef> out(alloc);
    if (content.empty())
        return out;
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
    return out;
}

keel::StringRef trimWs(keel::StringRef s) noexcept
{
    keel::usize a = 0u;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
    keel::usize b = s.size();
    while (b > a && (s[b - 1u] == ' ' || s[b - 1u] == '\t')) --b;
    return s.substr(a, b - a);
}

keel::String parseDelimiterOpt(const Value &val, keel::StringRef fn, keel::Allocator *mr)
{
    if (!val.isText())
        throw Error(keel::format("{}: 'Delimiter' must be text", fn));
    const keel::String raw = val.toString();
    const keel::StringRef s = raw.as_ref();
    if (s.equals_ignore_ascii_case("tab") || s == "\\t") return keel::String::from("\t", mr);
    if (s.equals_ignore_ascii_case("comma")) return keel::String::from(",", mr);
    if (s.equals_ignore_ascii_case("space")) return keel::String::from(" ", mr);
    if (s.equals_ignore_ascii_case("semi")) return keel::String::from(";", mr);
    if (s.equals_ignore_ascii_case("bar")) return keel::String::from("|", mr);
    return keel::String::from(s, mr);
}

keel::String stripCommentLines(keel::StringRef content, keel::StringRef prefix, keel::Allocator *mr)
{
    keel::String filtered(mr);
    filtered.reserve(content.size());
    keel::usize pos = 0u;
    while (pos <= content.size()) {
        const keel::usize nl = content.find('\n', pos);
        const keel::usize end = (nl == keel::kInvalidIndex) ? content.size() : nl;
        const keel::StringRef line = content.substr(pos, end - pos);
        const keel::StringRef trimmed = trimWs(line);
        if (trimmed.starts_with(prefix))
            filtered.push_back('\n');
        else {
            filtered.append(line);
            if (nl != keel::kInvalidIndex) filtered.push_back('\n');
        }
        if (nl == keel::kInvalidIndex) break;
        pos = nl + 1u;
    }
    return filtered;
}

} // namespace

Value fileread(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    const keel::String content = detail::slurpFileLocal(detail::effectiveFs(fs), filename, "fileread");
    return content.empty() ? Value::matrix(0u, 0u, ValueType::CHAR, mr) : charRow(mr, content.as_ref());
}

Value fileread(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    argcheck::ArgParser parser(opts, "fileread", 2u);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("encoding")) {
            if (!val.isText())
                throw Error("fileread: 'Encoding' must be text", 0, 0, "fileread", "", "numkit:fileread:invalidEncoding");
            const keel::String enc = val.toString();
            if (!enc.as_ref().equals_ignore_ascii_case("utf-8")
                && !enc.as_ref().equals_ignore_ascii_case("utf8")
                && !enc.as_ref().equals_ignore_ascii_case("us-ascii")
                && !enc.as_ref().equals_ignore_ascii_case("ascii")
                && !enc.as_ref().equals_ignore_ascii_case("iso-8859-1")
                && !enc.as_ref().equals_ignore_ascii_case("latin1")
                && !enc.as_ref().equals_ignore_ascii_case("system")) {
                throw Error(keel::format("fileread: unsupported encoding '{}'", enc).c_str(),
                            0, 0, "fileread", "", "numkit:fileread:invalidEncoding");
            }
        } else {
            throw Error(keel::format("fileread: unrecognized option '{}'", name).c_str(),
                        0, 0, "fileread", "", "numkit:fileread:unknownOption");
        }
    });
    return fileread(filename, fs, mr);
}

Value readlines(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    enum class EmptyRule : keel::u8 { Read, Skip, Error };
    EmptyRule emptyRule = EmptyRule::Read;
    bool trimWhite = false;

    argcheck::ArgParser parser(opts, "readlines", 2u);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("emptylineRule")) {
            if (!val.isText())
                throw Error("readlines: 'EmptyLineRule' must be text");
            const keel::String s = val.toString();
            if (s.as_ref().equals_ignore_ascii_case("read")) emptyRule = EmptyRule::Read;
            else if (s.as_ref().equals_ignore_ascii_case("skip")) emptyRule = EmptyRule::Skip;
            else if (s.as_ref().equals_ignore_ascii_case("error")) emptyRule = EmptyRule::Error;
            else throw Error(keel::format("readlines: invalid EmptyLineRule '{}'", s));
        } else if (name.equals_ignore_ascii_case("whitespacerule")) {
            if (!val.isText())
                throw Error("readlines: 'WhitespaceRule' must be text");
            const keel::String s = val.toString();
            if (s.as_ref().equals_ignore_ascii_case("preserve")) trimWhite = false;
            else if (s.as_ref().equals_ignore_ascii_case("trim")) trimWhite = true;
            else throw Error(keel::format("readlines: invalid WhitespaceRule '{}'", s));
        } else {
            throw Error(keel::format("readlines: unsupported option '{}'", name));
        }
    });

    const keel::String content = detail::slurpFileLocal(detail::effectiveFs(fs), filename, "readlines");
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    auto raw = splitLines(content.as_ref(), scratch.allocator());
    keel::Array<keel::StringRef> kept(scratch.allocator());
    kept.reserve(raw.size());
    for (keel::StringRef line : raw) {
        if (trimWhite)
            line = trimWs(line);
        if (line.empty()) {
            if (emptyRule == EmptyRule::Skip) continue;
            if (emptyRule == EmptyRule::Error)
                throw Error("readlines: empty line encountered", 0, 0, "readlines", "", "nk:readlines:emptyLine");
        }
        kept.push_back(line);
    }
    auto out = strings::array(kept.size(), 1u, mr);
    for (keel::usize i = 0u; i < kept.size(); ++i)
        strings::elemSet(out, i, kept[i]);
    return out;
}

Value readlines(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    return readlines(filename, {}, fs, mr);
}

void writelines(const Value &lines, keel::StringRef filename, keel::ArrayRef<Value> opts,
                FsContext *fs, keel::Allocator *mr)
{
    bool appendMode = false;
    enum class TrailRule : keel::u8 { Auto, Always, Never };
    TrailRule trailRule = TrailRule::Auto;

    argcheck::ArgParser parser(opts, "writelines", 3u);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("writemode")) {
            if (!val.isText())
                throw Error("writelines: 'WriteMode' must be text");
            const keel::String s = val.toString();
            if (s.as_ref().equals_ignore_ascii_case("overwrite")) appendMode = false;
            else if (s.as_ref().equals_ignore_ascii_case("append")) appendMode = true;
            else throw Error(keel::format("writelines: invalid WriteMode '{}'", s));
        } else if (name.equals_ignore_ascii_case("trailinglineendingrule")) {
            if (!val.isText())
                throw Error("writelines: 'TrailingLineEndingRule' must be text");
            const keel::String s = val.toString();
            if (s.as_ref().equals_ignore_ascii_case("auto")) trailRule = TrailRule::Auto;
            else if (s.as_ref().equals_ignore_ascii_case("always")) trailRule = TrailRule::Always;
            else if (s.as_ref().equals_ignore_ascii_case("never")) trailRule = TrailRule::Never;
            else throw Error(keel::format("writelines: invalid TrailingLineEndingRule '{}'", s));
        } else {
            throw Error(keel::format("writelines: unsupported option '{}'", name));
        }
    });

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::String> items(scratch.allocator());
    if (lines.type() == ValueType::STRING && lines.numel() != 1u) {
        for (keel::usize i = 0u; i < lines.numel(); ++i)
            items.push_back(keel::String::from(strings::elemRef(lines, i), scratch.allocator()));
    } else if (lines.isText()) {
        items.push_back(lines.toString());
    } else if (lines.isCell()) {
        for (keel::usize i = 0u; i < lines.numel(); ++i) {
            const Value &cell = cells::at(lines, i);
            if (!cell.isText()) {
                throw Error("writelines: each cell element must be a string",
                            0, 0, "writelines", "", "nk:writelines:badCell");
            }
            items.push_back(cell.toString());
        }
    } else {
        throw Error("writelines: lines must be a string, string array, or cell of strings",
                    0, 0, "writelines", "", "nk:writelines:badArg");
    }

    const keel::StringRef eol = keel::fs_line_ending();
    keel::String out(mr);
    for (keel::usize i = 0u; i < items.size(); ++i) {
        if (i > 0u) out.append(eol);
        out.append(items[i].as_ref());
    }
    if (!items.empty() && trailRule != TrailRule::Never)
        out.append(eol);
    detail::spitFileLocal(detail::effectiveFs(fs), filename, out.as_ref(), "writelines", appendMode);
}

void writelines(const Value &lines, keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    writelines(lines, filename, {}, fs, mr);
}

Value readmatrix(keel::StringRef filename, keel::ArrayRef<Value> opts, FsContext *fs, keel::Allocator *mr)
{
    keel::csv::MatrixReadOptions ropts;
    ropts.multi_delimiter = true;
    ropts.skip_header_rows = true;
    ropts.skip_blank_lines = true;
    ropts.layout = keel::csv::Layout::ColMajor;
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::String commentStyle(scratch.allocator());

    argcheck::ArgParser parser(opts, "readmatrix", 2u);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("numheaderlines")) {
            const keel::f64 d = val.toScalar();
            if (d < 0.0 || !keel::is_finite(d))
                throw Error("readmatrix: 'NumHeaderLines' must be a non-negative integer");
            ropts.skip_rows = keel::as<keel::usize>(d);
            ropts.skip_header_rows = false;
        } else if (name.equals_ignore_ascii_case("delimiter")) {
            const keel::String d = parseDelimiterOpt(val, "readmatrix", scratch.allocator());
            if (!d.empty()) {
                ropts.delimiter = d[0];
                ropts.multi_delimiter = false;
            }
        } else if (name.equals_ignore_ascii_case("commentstyle")) {
            if (!val.isText())
                throw Error("readmatrix: 'CommentStyle' must be text");
            commentStyle = val.toString();
            ropts.allow_comments = true;
        } else if (name.equals_ignore_ascii_case("range")) {
            keel::unused(val);
        } else {
            throw Error(keel::format("readmatrix: unsupported option '{}'", name));
        }
    });

    keel::String content = detail::slurpFileLocal(detail::effectiveFs(fs), filename, "readmatrix");
    if (!commentStyle.empty() && commentStyle != "%" && commentStyle != "#")
        content = stripCommentLines(content.as_ref(), commentStyle.as_ref(), scratch.allocator());
    return detail::readMatrixCsvValue(content.as_ref(), ropts, "readmatrix", mr);
}

Value readmatrix(keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    return readmatrix(filename, {}, fs, mr);
}

void writematrix(const Value &m, keel::StringRef filename, keel::ArrayRef<Value> opts,
                 FsContext *fs, keel::Allocator *mr)
{
    if (m.isComplex())
        throw Error("writematrix: complex matrices are not supported", 0, 0, "writematrix", "", "nk:writematrix:complex");
    if (m.dims().is3D())
        throw Error("writematrix: 3-D arrays are not supported", 0, 0, "writematrix", "", "nk:writematrix:nd");

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::String delim = keel::String::from(",", scratch.allocator());
    bool appendMode = false;

    argcheck::ArgParser parser(opts, "writematrix", 3u);
    parser.forEachRawNvPair([&](keel::StringRef name, const Value &val) {
        if (name.equals_ignore_ascii_case("delimiter")) {
            delim = parseDelimiterOpt(val, "writematrix", scratch.allocator());
        } else if (name.equals_ignore_ascii_case("writemode")) {
            if (!val.isText())
                throw Error("writematrix: 'WriteMode' must be text");
            const keel::String s = val.toString();
            if (s.as_ref().equals_ignore_ascii_case("overwrite")) appendMode = false;
            else if (s.as_ref().equals_ignore_ascii_case("append")) appendMode = true;
            else throw Error(keel::format("writematrix: invalid WriteMode '{}'", s));
        } else if (name.equals_ignore_ascii_case("quotestrings")) {
            keel::unused(val);
        } else {
            throw Error(keel::format("writematrix: unsupported option '{}'", name));
        }
    });

    const keel::ArrayRef<keel::f64> vals = coerce::viewDouble(m, scratch);
    keel::csv::MatrixWriteOptions wopts;
    wopts.delimiter = delim.as_ref();
    wopts.newline = "\n";
    wopts.precision = 15;
    wopts.clean_integers = true;
    wopts.layout = keel::csv::Layout::ColMajor;
    const keel::String content = keel::csv::write_matrix(vals, m.dims().rows(), m.dims().cols(), wopts, mr);
    detail::spitFileLocal(detail::effectiveFs(fs), filename, content.as_ref(), "writematrix", appendMode);
}

void writematrix(const Value &m, keel::StringRef filename, FsContext *fs, keel::Allocator *mr)
{
    writematrix(m, filename, {}, fs, mr);
}

void type(keel::StringRef filename, keel::FunctionRef<void(keel::StringRef)> out,
          FsContext *fs, keel::Allocator *)
{
    const keel::String content = detail::slurpFileLocal(detail::effectiveFs(fs), filename, "type");
    out(content.as_ref());
    if (content.empty() || content.back() != '\n')
        out("\n");
}

namespace detail {

Value io_fileread(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "fileread: requires a filename string", "fileread", "nk:fileread:nargin");
    return fileread(fname.as_ref(), opts, ctxFsMut(ctx), mr);
}

Value io_readlines(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "readlines: requires a filename string", "readlines", "nk:readlines:nargin");
    return readlines(fname.as_ref(), opts, ctxFsMut(ctx), mr);
}

void io_writelines(const Value &lines, const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "writelines: filename must be a string", "writelines", "nk:writelines:badFilename");
    writelines(lines, fname.as_ref(), opts, ctxFsMut(ctx), mr);
}

Value io_readmatrix(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "readmatrix: requires a filename string", "readmatrix", "nk:readmatrix:nargin");
    return readmatrix(fname.as_ref(), opts, ctxFsMut(ctx), mr);
}

void io_writematrix(const Value &m, const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "writematrix: filename must be a string", "writematrix", "nk:writematrix:badFilename");
    writematrix(m, fname.as_ref(), opts, ctxFsMut(ctx), mr);
}

void io_type(const Value &filename, PluginContext *ctx, keel::Allocator *mr)
{
    const keel::String fname = requireTextArg(filename, "type: requires a filename string", "type", "nk:type:nargin");
    auto sink = [ctx](keel::StringRef s) { if (ctx) ctx->outputText(s); };
    type(fname.as_ref(), sink, ctxFsMut(ctx), mr);
}

} // namespace detail

} // namespace numkit::io
