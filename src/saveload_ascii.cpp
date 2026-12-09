// src/saveload_ascii.cpp
//
// Workspace-persistence ASCII backend (save -ascii / load ASCII matrices).

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/value/error.hpp>

namespace numkit::io::detail {

void saveAsciiCtx(PluginContext *ctx, Environment *env,
                  keel::StringRef filename,
                  keel::ArrayRef<keel::String> varnames)
{
    if (varnames.empty())
        throw Error("save: at least one variable name is required");

    keel::String out;
    for (keel::usize vi = 0u; vi < varnames.size(); ++vi) {
        const Value *v = ctx ? ctx->getEnvVar(env, varnames[vi].as_ref()) : nullptr;
        if (!v)
            throw Error(keel::format("save: variable '{}' not found", varnames[vi]));
        if (v->type() != ValueType::DOUBLE)
            throw Error("save: only numeric (double) variables supported in ascii mode");
        const auto d = v->dims();
        const keel::usize rows = d.rows();
        const keel::usize cols = d.cols();
        if (vi > 0u) out.push_back('\n');
        if (rows == 0u || cols == 0u) continue;
        for (keel::usize r = 0u; r < rows; ++r) {
            for (keel::usize c = 0u; c < cols; ++c) {
                if (c > 0u) out.push_back(' ');
                char buf[64];
                out.append(keel::format_f64_general_to((*v)(r, c), 17, buf));
            }
            out.push_back('\n');
        }
    }

    auto resolved = resolveWithCtx(ctx, filename);
    if (!resolved.fs)
        throw Error(keel::format("save: cannot resolve '{}'", filename));
    try {
        resolved.fs->writeFile(resolved.path.as_ref(), out.as_ref());
    } catch (const keel::Exception &e) {
        throw Error(keel::format("save: {}", e.what()));
    }
}

void loadAsciiCtx(PluginContext *ctx, Environment *env,
                  keel::StringRef filename,
                  keel::MutArrayRef<Value> outs)
{
    keel::Allocator *mr = ctx ? ctx->allocator() : nullptr;
    auto resolved = resolveWithCtx(ctx, filename);
    if (!resolved.fs)
        throw Error(keel::format("load: cannot resolve '{}'", filename));
    keel::String content;
    try {
        content = resolved.fs->readFile(resolved.path.as_ref());
    } catch (const keel::Exception &e) {
        throw Error(keel::format("load: {}", e.what()));
    }

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Array<keel::Array<keel::f64>> rows(scratch.allocator());
    keel::String line(scratch.allocator());
    keel::usize p = 0u;
    while (p <= content.size()) {
        const keel::usize nl = content.find('\n', p);
        const keel::usize end = (nl == keel::kInvalidIndex) ? content.size() : nl;
        if (end == p && nl == keel::kInvalidIndex) break;
        line.assign(content.substr(p, end - p));
        p = (nl == keel::kInvalidIndex) ? content.size() + 1u : nl + 1u;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        keel::usize ws = 0u;
        while (ws < line.size() && (line[ws] == ' ' || line[ws] == '\t'))
            ++ws;
        if (ws == line.size()) continue;
        if (line[ws] == '%' || line[ws] == '#') continue;

        keel::Array<keel::f64> row(scratch.allocator());
        keel::usize q = ws;
        while (q < line.size()) {
            while (q < line.size() && (keel::is_ascii_space(line[q]) || line[q] == ',')) ++q;
            if (q >= line.size()) break;
            const keel::usize tstart = q;
            while (q < line.size() && !keel::is_ascii_space(line[q]) && line[q] != ',') ++q;
            const keel::StringRef tok = line.as_ref().substr(tstart, q - tstart);
            const auto parsed = keel::parse_f64(tok);
            if (!parsed.is_ok())
                throw Error(keel::format("load: parse error near '{}'", line.substr(tstart)));
            row.push_back(parsed.value());
        }
        rows.push_back(keel::move(row));
    }

    if (rows.empty())
        throw Error("load: no numeric data found");
    const keel::usize cols = rows[0].size();
    for (auto &r : rows) {
        if (r.size() != cols)
            throw Error("load: inconsistent column count across rows");
    }
    const keel::usize nrows = rows.size();

    Value M;
    if (nrows == 1u && cols == 1u) {
        M = Value::scalar(rows[0][0], mr);
    } else {
        M = Value::matrix(nrows, cols, ValueType::DOUBLE, mr);
        keel::f64 *data = M.doubleDataMut();
        for (keel::usize r = 0u; r < nrows; ++r)
            for (keel::usize c = 0u; c < cols; ++c)
                data[c * nrows + r] = rows[r][c];
    }

    if (!outs.empty()) {
        outs[0] = keel::move(M);
        return;
    }

    keel::StringRef stem = filename;
    for (keel::usize i = stem.size(); i > 0u; --i) {
        const char c = stem[i - 1u];
        if (c == '/' || c == '\\' || c == ':') {
            stem = stem.substr(i);
            break;
        }
    }
    const keel::usize dot = stem.rfind('.');
    if (dot != keel::kInvalidIndex && dot > 0u)
        stem = stem.substr(0u, dot);
    if (stem.empty() || !(keel::is_ascii_alpha(stem[0]) || stem[0] == '_'))
        throw Error("load: cannot derive a valid variable name from filename");
    if (ctx) {
        ctx->setEnvVar(env, stem, M);
        ctx->assignToCaller(0, stem, keel::move(M));
    }
}

} // namespace numkit::io::detail
