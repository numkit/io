// src/saveload_ascii.cpp
//
// Workspace-persistence ASCII backend (save -ascii / load ASCII matrices).

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/csv.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/value/error.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io::detail {

void saveAsciiCtx(PluginContext *ctx, Environment *env,
                  keel::StringRef filename,
                  keel::ArrayRef<keel::String> varnames,
                  bool asciiDouble,
                  bool asciiTabs)
{
    if (varnames.empty())
        throw Error("save: at least one variable name is required");

    keel::ArenaTemp scratch = keel::get_scratch(ctx ? ctx->allocator() : nullptr);
    keel::csv::MatrixWriteOptions wopts;
    wopts.delimiter = asciiTabs ? "\t" : " ";
    wopts.precision = asciiDouble ? 17 : 8;
    wopts.layout = keel::csv::Layout::ColMajor;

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
        const keel::ArrayRef<keel::f64> vals = numkit::coerce::viewDouble(*v, scratch);
        out.append(keel::csv::write_matrix(vals, rows, cols, wopts, scratch.allocator()).as_ref());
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

    keel::csv::MatrixReadOptions ropts;
    ropts.allow_comments = true;
    ropts.strict_tokens = true;
    ropts.require_non_empty = true;
    ropts.require_uniform_cols = true;
    ropts.layout = keel::csv::Layout::ColMajor;

    auto res = keel::csv::read_matrix(content.as_ref(), ropts, mr);
    if (!res.is_ok()) {
        const auto &err = res.error();
        switch (err.code) {
            case keel::csv::ErrorCode::EmptyData:
                throw Error("load: no numeric data found");
            case keel::csv::ErrorCode::InconsistentColumns:
                throw Error("load: inconsistent column count across rows");
            default:
                throw Error(keel::format("load: {}", err.message));
        }
    }

    const auto &mat = res.value();
    Value M;
    if (mat.rows == 1u && mat.cols == 1u) {
        M = Value::scalar(mat.data[0], mr);
    } else {
        M = Value::matrix(mat.rows, mat.cols, ValueType::DOUBLE, mr);
        keel::mem_copy(M.dataMut<keel::f64>(), mat.data.data(), mat.data.size() * sizeof(keel::f64));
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
