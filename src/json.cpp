// src/json.cpp
//
// JSON encoding and decoding (jsonencode / jsondecode) backed by keel::json.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/json.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>
#include <numkit/value/struct_ops.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace {

void encodeValue(const Value &v, keel::json::Writer &w, bool convertInfAndNaN)
{
    if (v.type() == ValueType::STRING && v.numel() != 1u) {
        w.begin_array();
        for (keel::usize i = 0u; i < v.numel(); ++i)
            w.string_value(strings::elemRef(v, i));
        w.end_array();
        return;
    }
    if (v.isText()) {
        w.string_value(v.toString().as_ref());
        return;
    }
    if (v.isLogical() && v.numel() == 1u) {
        w.bool_value(v.toBool());
        return;
    }
    if (v.isCell()) {
        w.begin_array();
        for (keel::usize i = 0u; i < v.numel(); ++i)
            encodeValue(cells::at(v, i), w, convertInfAndNaN);
        w.end_array();
        return;
    }
    if (v.isStruct()) {
        if (v.numel() == 0u) {
            w.begin_array();
            w.end_array();
            return;
        }
        const auto fields = structs::fieldNamesInOrder(v);
        if (v.numel() == 1u) {
            w.begin_object();
            for (keel::usize i = 0u; i < fields.size(); ++i) {
                w.key(fields[i].as_ref());
                encodeValue(structs::field(v, fields[i]), w, convertInfAndNaN);
            }
            w.end_object();
            return;
        }
        w.begin_array();
        for (keel::usize elem = 0u; elem < v.numel(); ++elem) {
            w.begin_object();
            const auto &m = structs::arrayElem(v, elem);
            for (keel::usize fi = 0u; fi < fields.size(); ++fi) {
                w.key(fields[fi].as_ref());
                if (const Value *fv = m.get(fields[fi]))
                    encodeValue(*fv, w, convertInfAndNaN);
                else
                    w.null_value();
            }
            w.end_object();
        }
        w.end_array();
        return;
    }
    if (v.isNumeric() || v.isLogical()) {
        if (v.isEmpty()) {
            w.begin_array();
            w.end_array();
            return;
        }
        auto emitScalar = [&](keel::f64 d) {
            if (!keel::is_finite(d)) {
                if (convertInfAndNaN) {
                    w.null_value();
                } else if (keel::is_nan(d)) {
                    w.raw_json("NaN");
                } else if (d > 0.0) {
                    w.raw_json("Infinity");
                } else {
                    w.raw_json("-Infinity");
                }
                return;
            }
            w.double_value(d);
        };
        if (v.numel() == 1u) {
            emitScalar(v.toComplexScalar().real());
            return;
        }
        keel::ArenaTemp scratch = keel::get_scratch();
        const auto dv = coerce::viewDouble(v, scratch);
        const keel::usize R = v.dims().rows();
        const keel::usize C = v.dims().cols();
        if (R == 1u || C == 1u) {
            w.begin_array();
            for (keel::usize i = 0u; i < v.numel(); ++i)
                emitScalar(dv[i]);
            w.end_array();
            return;
        }
        w.begin_array();
        for (keel::usize r = 0u; r < R; ++r) {
            w.begin_array();
            for (keel::usize c = 0u; c < C; ++c)
                emitScalar(dv[r + c * R]);
            w.end_array();
        }
        w.end_array();
        return;
    }
    w.null_value();
}

Value decodeJsonView(keel::json::ValueView view, keel::Allocator *mr)
{
    switch (view.kind()) {
    case keel::json::Kind::Absent:
    case keel::json::Kind::Null:
        return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);
    case keel::json::Kind::Bool:
        return Value::logicalScalar(view.bool_or(false), mr);
    case keel::json::Kind::Int:
    case keel::json::Kind::Uint:
    case keel::json::Kind::Double:
        return Value::scalar(view.f64_or(0.0), mr);
    case keel::json::Kind::String:
        return Value::fromString(view.str_or({}), mr);
    case keel::json::Kind::Object: {
        Value st = structs::create(mr);
        for (const auto member : view.object_or_empty()) {
            structs::setField(st, 0u, member.key, decodeJsonView(member.value, mr));
        }
        return st;
    }
    case keel::json::Kind::Array: {
        const keel::json::ArrayView arr = view.array_or_empty();
        if (arr.empty())
            return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);

        bool anyNum = false;
        bool allNumOrNull = true;
        for (const keel::json::ValueView el : arr) {
            const auto k = el.kind();
            if (k == keel::json::Kind::Int || k == keel::json::Kind::Uint || k == keel::json::Kind::Double) {
                anyNum = true;
            } else if (k != keel::json::Kind::Null) {
                allNumOrNull = false;
                break;
            }
        }
        if (anyNum && allNumOrNull) {
            Value v = Value::matrix(arr.size(), 1u, ValueType::DOUBLE, mr);
            keel::f64 *dst = v.dataMut<keel::f64>();
            keel::usize idx = 0u;
            for (const keel::json::ValueView el : arr) {
                dst[idx++] = (el.kind() == keel::json::Kind::Null)
                    ? keel::Limits<keel::f64>::quiet_nan()
                    : el.f64_or(0.0);
            }
            return v;
        }

        keel::Array<Value> elems(mr);
        elems.reserve(arr.size());
        for (const keel::json::ValueView el : arr)
            elems.push_back(decodeJsonView(el, mr));

        bool allScalarNum = true;
        for (const auto &e : elems) {
            if (!(e.isNumeric() && e.numel() == 1u)) {
                allScalarNum = false;
                break;
            }
        }
        if (allScalarNum) {
            Value v = Value::matrix(elems.size(), 1u, ValueType::DOUBLE, mr);
            for (keel::usize i = 0u; i < elems.size(); ++i)
                v.dataMut<keel::f64>()[i] = elems[i].toScalar();
            return v;
        }

        bool allVecNumSameLen = elems[0].isNumeric()
                             && elems[0].numel() >= 1u
                             && (elems[0].dims().rows() == 1u || elems[0].dims().cols() == 1u);
        const keel::usize C = allVecNumSameLen ? elems[0].numel() : 0u;
        for (const auto &e : elems) {
            if (!(e.isNumeric() && e.numel() == C && (e.dims().rows() == 1u || e.dims().cols() == 1u))) {
                allVecNumSameLen = false;
                break;
            }
        }
        if (allVecNumSameLen && C > 0u) {
            const keel::usize R = elems.size();
            Value v = Value::matrix(R, C, ValueType::DOUBLE, mr);
            keel::f64 *dst = v.dataMut<keel::f64>();
            keel::ArenaTemp scratch = keel::get_scratch(mr);
            for (keel::usize r = 0u; r < R; ++r) {
                const auto rv = coerce::viewDouble(elems[r], scratch);
                for (keel::usize c = 0u; c < C; ++c)
                    dst[r + c * R] = rv[c];
            }
            return v;
        }

        bool allSameStruct = elems[0].isStruct() && elems[0].numel() == 1u;
        if (allSameStruct) {
            const keel::Array<keel::String> f0 = structs::fieldNamesInOrder(elems[0], mr);
            for (keel::usize i = 1u; i < elems.size(); ++i) {
                if (!elems[i].isStruct() || elems[i].numel() != 1u
                    || structs::fields(elems[i]).size() != f0.size()) {
                    allSameStruct = false;
                    break;
                }
                for (keel::usize k = 0u; k < f0.size(); ++k) {
                    if (!structs::hasField(elems[i], f0[k])) {
                        allSameStruct = false;
                        break;
                    }
                }
                if (!allSameStruct) break;
            }
            if (allSameStruct) {
                Value sa = structs::createArray(elems.size(), 1u, mr);
                for (keel::usize i = 0u; i < elems.size(); ++i) {
                    for (keel::usize k = 0u; k < f0.size(); ++k)
                        structs::setField(sa, i, f0[k], structs::field(elems[i], f0[k]));
                }
                return sa;
            }
        }

        Value cell = cells::create(elems.size(), 1u, mr);
        for (keel::usize i = 0u; i < elems.size(); ++i)
            cells::atMut(cell, i) = keel::move(elems[i]);
        return cell;
    }
    }
    return Value::matrix(0u, 0u, ValueType::DOUBLE, mr);
}

} // namespace

Value jsonencode(const Value &v, keel::ArrayRef<Value> opts, keel::Allocator *mr)
{
    bool prettyPrint = false;
    bool convertInfAndNaN = true;
    argcheck::ArgParser parser(opts, "jsonencode", 2u);
    parser.forEachRawNvPair(
        [&](keel::StringRef k, const Value &val) {
            if (k.equals_ignore_ascii_case("PrettyPrint")) {
                prettyPrint = val.isLogical() ? val.toBool() : (val.toScalar() != 0.0);
            } else if (k.equals_ignore_ascii_case("ConvertInfAndNaN")) {
                convertInfAndNaN = val.isLogical() ? val.toBool() : (val.toScalar() != 0.0);
            } else {
                throw Error(keel::format("jsonencode: unrecognized parameter '{}'", k),
                            0, 0, "jsonencode", "", "nk:jsonencode:badParamName");
            }
        },
        "nk:jsonencode:badParamName");

    keel::json::WriteOptions wopts = prettyPrint
        ? keel::json::WriteOptions::pretty_print(2u)
        : keel::json::WriteOptions::compact();
    wopts.preserve_float_type = false;

    keel::String out(mr);
    keel::json::Writer writer(out, wopts);
    encodeValue(v, writer, convertInfAndNaN);
    writer.finish();
    return Value::fromString(out.as_ref(), mr);
}

Value jsondecode(const Value &text, keel::ArrayRef<Value>, keel::Allocator *mr)
{
    if (!text.isText())
        throw Error("jsondecode: input must be a character vector or string",
                    0, 0, "jsondecode", "", "nk:jsondecode:invalidInput");
    const keel::String raw = text.toString();
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::json::ParseOptions popts;
    popts.allow_utf8_bom = true;
    auto doc = keel::json::parse(raw.as_ref(), popts, scratch.allocator());
    if (doc.is_err()) {
        throw Error("jsondecode: invalid JSON syntax",
                    0, 0, "jsondecode", "", "nk:jsondecode:invalidJson");
    }
    return decodeJsonView(doc->root(), mr);
}

} // namespace numkit::io
