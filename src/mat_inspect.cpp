// src/mat_inspect.cpp
//
// Binary .mat variable metadata inspector registered on PluginContext for who/whos -file.

#include "io_internal.hpp"

#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/matfile.h>
#include <keel/string.h>
#include <keel/arena.h>

#include <numkit/sys/host_hooks.hpp>
#include <numkit/value/error.hpp>

namespace numkit::io::detail {

namespace {

ValueType mapMatClass(keel::matfile::MatClass kind) noexcept
{
    switch (kind) {
    case keel::matfile::MatClass::Double:  return ValueType::DOUBLE;
    case keel::matfile::MatClass::Single:  return ValueType::SINGLE;
    case keel::matfile::MatClass::Int8:    return ValueType::INT8;
    case keel::matfile::MatClass::Uint8:   return ValueType::UINT8;
    case keel::matfile::MatClass::Int16:   return ValueType::INT16;
    case keel::matfile::MatClass::Uint16:  return ValueType::UINT16;
    case keel::matfile::MatClass::Int32:   return ValueType::INT32;
    case keel::matfile::MatClass::Uint32:  return ValueType::UINT32;
    case keel::matfile::MatClass::Int64:   return ValueType::INT64;
    case keel::matfile::MatClass::Uint64:  return ValueType::UINT64;
    case keel::matfile::MatClass::Logical: return ValueType::LOGICAL;
    case keel::matfile::MatClass::Char:    return ValueType::CHAR;
    case keel::matfile::MatClass::Cell:    return ValueType::CELL;
    case keel::matfile::MatClass::Struct:  return ValueType::STRUCT;
    case keel::matfile::MatClass::Object:  return ValueType::OBJECT;
    default:                               return ValueType::DOUBLE;
    }
}

keel::usize estimateMatArrayBytes(const keel::matfile::MatArray &arr) noexcept
{
    keel::usize total = arr.data.size() + arr.imag_data.size();
    if (total == 0u) {
        const keel::usize elemBytes = keel::matfile::class_element_bytes(arr.kind);
        if (elemBytes > 0u) {
            total = arr.numel() * elemBytes * (arr.is_complex ? 2u : 1u);
        }
    }
    if (arr.kind == keel::matfile::MatClass::Cell) {
        const keel::usize n = arr.numel();
        for (keel::usize i = 0u; i < n; ++i) {
            if (auto child = arr.cell(i))
                total += estimateMatArrayBytes(*child);
        }
    } else if (arr.kind == keel::matfile::MatClass::Struct
               || arr.kind == keel::matfile::MatClass::Object) {
        const keel::usize nf = arr.field_names().size();
        const keel::usize n = arr.numel();
        for (keel::usize ei = 0u; ei < n; ++ei) {
            for (keel::usize fi = 0u; fi < nf; ++fi) {
                if (auto fv = arr.field(ei, fi))
                    total += estimateMatArrayBytes(*fv);
            }
        }
    }
    return total;
}

} // namespace

bool inspectMatFile(const FsContext::ResolvedPath &rp,
                    keel::Array<sys::MatVarInfo> &outVars,
                    keel::Allocator *mr)
{
    if (!rp.fs || !rp.fs->exists(rp.path.as_ref()))
        return false;
    keel::String bytes;
    try {
        bytes = rp.fs->readFileBytes(rp.path.as_ref());
    } catch (...) {
        return false;
    }
    if (bytes.size() < 8u)
        return false;

    keel::Allocator *alloc = mr ? mr : keel::default_allocator();
    keel::ArenaTemp scratch = keel::get_scratch(alloc);
    keel::matfile::MatReadOptions opts;
    opts.max_rank = keel::as<keel::usize>(Dims::kMaxRank);
    auto decoded = keel::matfile::decode(
        keel::ByteRef(reinterpret_cast<const keel::u8 *>(bytes.data()), bytes.size()),
        opts, scratch.allocator());
    if (!decoded.is_ok())
        return false;

    outVars.clear();
    outVars.reserve(decoded->vars.size());
    for (keel::usize i = 0u; i < decoded->vars.size(); ++i) {
        const auto &v = decoded->vars[i];
        if (v.name.empty())
            continue;
        sys::MatVarInfo info;
        info.name = v.name.clone(alloc);
        const keel::i32 nd = v.value.rank() < 2u
            ? 2
            : keel::min(keel::as<keel::i32>(v.value.rank()), Dims::kMaxRank);
        keel::usize d[Dims::kMaxRank]{};
        for (keel::i32 k = 0; k < nd; ++k) {
            d[k] = (keel::as<keel::usize>(k) < v.value.rank())
                ? v.value.dims[keel::as<keel::usize>(k)]
                : keel::usize{1u};
        }
        info.dims = Dims(d, nd);
        info.type = mapMatClass(v.value.kind);
        if (v.value.is_complex) {
            if (info.type == ValueType::DOUBLE) info.type = ValueType::COMPLEX;
            else if (info.type == ValueType::SINGLE) info.type = ValueType::COMPLEX_SINGLE;
        }
        info.isComplex = v.value.is_complex;
        info.bytes = estimateMatArrayBytes(v.value);
        outVars.push_back(keel::move(info));
    }
    return true;
}

} // namespace numkit::io::detail
