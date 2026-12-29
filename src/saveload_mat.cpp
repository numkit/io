// src/saveload_mat.cpp
//
// Binary .mat save/load over keel::matfile (MAT4, MAT5 -v6/-v7, and v7.3).

#include "io_internal.hpp"

#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/complex.h>
#include <keel/core.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/matfile.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>

#include <numkit/sys/vfs.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/object.hpp>
#include <numkit/value/coercions.hpp>
#include <numkit/value/subscripts.hpp>
#include <numkit/value/value_factory.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>
#include <numkit/value/struct_ops.hpp>

namespace numkit::io {

namespace {

Value createMatrix(const Dims &dims, ValueType vt, keel::Allocator *mr) { return Value::forDims(dims, vt, mr); }

Value createComplexMatrix(const Dims &dims, keel::Allocator *mr)
{
    if (dims.ndims() <= 2) return numkit::createComplexMatrix(dims.rows(), dims.cols(), mr);
    Value v = Value::forDims(dims, ValueType::DOUBLE, mr);
    coerce::promoteToComplex(v, mr);
    return v;
}

Value createCell(const Dims &dims, keel::Allocator *mr)
{
    if (dims.ndims() <= 2) return cells::create(dims.rows(), dims.cols(), mr);
    if (dims.ndims() == 3) return cells::create3D(dims.dim(0), dims.dim(1), dims.dim(2), mr);
    keel::usize d[Dims::kMaxRank];
    for (keel::i32 i = 0; i < dims.ndims(); ++i) d[i] = dims.dim(i);
    return cells::createND(d, dims.ndims(), mr);
}

keel::matfile::MatClass valueTypeToMatClass(ValueType vt) noexcept
{
    using keel::matfile::MatClass;
    static constexpr MatClass kMap[] = {
        MatClass::Double, MatClass::Double, MatClass::Double, MatClass::Single,   // EMPTY, DOUBLE, COMPLEX, COMPLEX_SINGLE
        MatClass::Logical, MatClass::Char,  MatClass::Cell,   MatClass::Struct,   // LOGICAL, CHAR, CELL, STRUCT
        MatClass::Double, MatClass::Int8,   MatClass::Int16,  MatClass::Int32,    // FUNC_HANDLE, INT8, INT16, INT32
        MatClass::Int64,  MatClass::Uint8,  MatClass::Uint16, MatClass::Uint32,   // INT64, UINT8, UINT16, UINT32
        MatClass::Uint64, MatClass::Single, MatClass::Double, MatClass::Object,   // UINT64, SINGLE, STRING, OBJECT
        MatClass::Double, MatClass::Double,                                       // CSL, NONE
    };
    static_assert(sizeof(kMap) / sizeof(kMap[0]) == keel::as<keel::usize>(ValueType::NONE) + 1u);
    const auto idx = keel::as<keel::usize>(vt);
    return (idx < sizeof(kMap) / sizeof(kMap[0])) ? kMap[idx] : MatClass::Double;
}

ValueType matClassToValueType(keel::matfile::MatClass kind) noexcept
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
        default:                               return ValueType::DOUBLE;
    }
}

keel::matfile::MatArray valueToMatArray(const Value &v, keel::Allocator *alloc)
{
    if (v.isSparse())
        return detail::sparseToMatArray(v, alloc);
    if (v.type() == ValueType::STRING) {
        const Dims &d = v.dims();
        keel::usize dimsBuf[Dims::kMaxRank];
        const keel::i32 nd = d.ndims();
        for (keel::i32 i = 0; i < nd; ++i) dimsBuf[i] = d.dim(i);
        const keel::ArrayRef<keel::usize> dRef(dimsBuf, keel::as<keel::usize>(nd));
        const keel::usize objDims[2] = {1u, 1u};
        const keel::StringRef fnames[2] = {"chars", "missing"};
        keel::matfile::MatArray obj = keel::matfile::MatArray::make_object(
            "numkit_string", keel::ArrayRef<keel::usize>(objDims, 2u),
            keel::ArrayRef<keel::StringRef>(fnames, 2u), alloc);
        keel::matfile::MatArray chars = keel::matfile::MatArray::make_cell(dRef, alloc);
        keel::matfile::MatArray miss = keel::matfile::MatArray::make_dense(
            keel::matfile::MatClass::Logical, dRef, false, alloc);
        for (keel::usize i = 0u; i < v.numel(); ++i) {
            const bool m = strings::isMissing(v, i);
            miss.data[i] = m ? keel::u8{1u} : keel::u8{0u};
            *chars.cell_mut(i) = keel::matfile::MatArray::from_string(
                m ? keel::StringRef("") : strings::elemRef(v, i), alloc);
        }
        *obj.field_mut(0u, 0u) = keel::move(chars);
        *obj.field_mut(0u, 1u) = keel::move(miss);
        return obj;
    }

    if (v.isFuncHandle()) {
        const keel::usize zdims[2] = {0u, 0u};
        return keel::matfile::MatArray::make_dense(
            keel::matfile::MatClass::Double, keel::ArrayRef<keel::usize>(zdims, 2u), false, alloc);
    }

    const Dims &d = v.dims();
    keel::usize dimsBuf[Dims::kMaxRank];
    keel::i32 nd = d.ndims();
    while (nd > 2 && d.dim(nd - 1) == 1u) --nd;
    if (nd < 2) nd = 2;
    for (keel::i32 i = 0; i < nd; ++i) dimsBuf[i] = d.dim(i);
    const keel::ArrayRef<keel::usize> dimsRef(dimsBuf, keel::as<keel::usize>(nd));
    const keel::usize numElems = d.numel();

    if (v.type() == ValueType::CELL) {
        keel::matfile::MatArray cell = keel::matfile::MatArray::make_cell(dimsRef, alloc);
        for (keel::usize i = 0u; i < numElems; ++i) {
            *cell.cell_mut(i) = valueToMatArray(cells::at(v, i), alloc);
        }
        return cell;
    }

    if (v.type() == ValueType::STRUCT || v.type() == ValueType::OBJECT) {
        keel::Array<keel::String> fnames(alloc);
        if (v.type() == ValueType::OBJECT) {
            if (const auto *st = objects::stateConst(v)) {
                fnames.reserve(st->props.size());
                for (auto [key, val] : st->props) {
                    keel::unused(val);
                    fnames.push_back(key.clone(alloc));
                }
                keel::sort(fnames);
            }
        } else {
            auto fnOrder = structs::fieldNamesInOrder(v);
            fnames.reserve(fnOrder.size());
            for (const auto &fn : fnOrder) fnames.push_back(fn.clone(alloc));
        }

        keel::Array<keel::StringRef> fnameRefs(alloc);
        fnameRefs.reserve(fnames.size());
        for (keel::usize fi = 0u; fi < fnames.size(); ++fi) fnameRefs.push_back(fnames[fi].as_ref());

        keel::matfile::MatArray out = (v.type() == ValueType::OBJECT)
            ? keel::matfile::MatArray::make_object(objects::classNameRef(v), dimsRef,
                                                   keel::ArrayRef<keel::StringRef>(fnameRefs.data(), fnameRefs.size()), alloc)
            : keel::matfile::MatArray::make_struct(dimsRef,
                                                   keel::ArrayRef<keel::StringRef>(fnameRefs.data(), fnameRefs.size()), alloc);

        for (keel::usize ei = 0u; ei < numElems; ++ei) {
            for (keel::usize fi = 0u; fi < fnames.size(); ++fi) {
                Value fval;
                if (v.type() == ValueType::OBJECT) {
                    if (const auto *st = objects::stateAt(v, ei)) {
                        if (const Value *fv = st->props.get(fnames[fi])) fval = *fv;
                    }
                } else if (structs::isArray(v)) {
                    const auto &m = structs::arrayElem(v, ei);
                    if (const Value *fv = m.get(fnames[fi])) fval = *fv;
                } else {
                    const auto &m = structs::fields(v);
                    if (const Value *fv = m.get(fnames[fi])) fval = *fv;
                }
                *out.field_mut(ei, fi) = valueToMatArray(fval, alloc);
            }
        }
        return out;
    }

    if (v.type() == ValueType::CHAR) {
        const keel::StringRef rawStr(v.data<char>(), numElems);
        if (nd == 2 && dimsBuf[0] == 1u) {
            bool nonAscii = false;
            for (keel::usize i = 0u; i < numElems; ++i) {
                if (keel::as<keel::u8>(rawStr[i]) >= 0x80u) {
                    nonAscii = true;
                    break;
                }
            }
            if (nonAscii) return keel::matfile::MatArray::from_utf8(rawStr, alloc);
        }
        return keel::matfile::MatArray::from_ascii(dimsRef, rawStr, alloc);
    }

    if (v.type() == ValueType::COMPLEX) {
        return keel::matfile::MatArray::from_c64(dimsRef, keel::ArrayRef<keel::c64>(v.data<keel::c64>(), numElems), alloc);
    }

    if (v.type() == ValueType::COMPLEX_SINGLE) {
        return keel::matfile::MatArray::from_c32(dimsRef, keel::ArrayRef<keel::c32>(v.data<keel::c32>(), numElems), alloc);
    }

    if (v.type() == ValueType::LOGICAL) {
        return keel::matfile::MatArray::from_logical(dimsRef, keel::ArrayRef<keel::u8>(v.logicalSpan().data(), numElems), alloc);
    }

    keel::matfile::MatArray out = keel::matfile::MatArray::make_dense(valueTypeToMatClass(v.type()), dimsRef, false, alloc);
    const keel::ByteRef srcBytes = v.byteView();
    if (!srcBytes.empty() && out.data.size() >= srcBytes.size()) {
        keel::mem_copy(out.data.data(), srcBytes.data(), srcBytes.size());
    }
    return out;
}

keel::f64 readMatScalarAsDouble(const keel::matfile::MatArray &arr, const keel::Array<keel::u8> &buf, keel::usize idx) noexcept
{
    switch (arr.kind) {
        case keel::matfile::MatClass::Double:
            return reinterpret_cast<const keel::f64 *>(buf.data())[idx];
        case keel::matfile::MatClass::Single:
            return keel::as<keel::f64>(reinterpret_cast<const keel::f32 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Int8:
            return keel::as<keel::f64>(reinterpret_cast<const keel::i8 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Uint8:
        case keel::matfile::MatClass::Logical:
            return keel::as<keel::f64>(buf[idx]);
        case keel::matfile::MatClass::Int16:
            return keel::as<keel::f64>(reinterpret_cast<const keel::i16 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Uint16:
            return keel::as<keel::f64>(reinterpret_cast<const keel::u16 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Int32:
            return keel::as<keel::f64>(reinterpret_cast<const keel::i32 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Uint32:
            return keel::as<keel::f64>(reinterpret_cast<const keel::u32 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Int64:
            return keel::as<keel::f64>(reinterpret_cast<const keel::i64 *>(buf.data())[idx]);
        case keel::matfile::MatClass::Uint64:
            return keel::as<keel::f64>(reinterpret_cast<const keel::u64 *>(buf.data())[idx]);
        default:
            return 0.0;
    }
}

Value matArrayToValue(const keel::matfile::MatArray &arr, keel::Allocator *mr)
{
    if (arr.rank() > keel::as<keel::usize>(Dims::kMaxRank)) {
        throw Error("load: MAT5 array rank exceeds maximum supported rank");
    }
    const keel::i32 nd = arr.rank() < 2u ? 2 : keel::as<keel::i32>(arr.rank());
    keel::usize d[Dims::kMaxRank];
    for (keel::i32 i = 0; i < nd; ++i) {
        d[i] = (keel::as<keel::usize>(i) < arr.rank()) ? arr.dims[keel::as<keel::usize>(i)] : keel::usize{1u};
    }
    const Dims shape(d, nd);
    const keel::usize numElems = shape.numel();

    if (arr.kind == keel::matfile::MatClass::Cell) {
        Value result = createCell(shape, mr);
        for (keel::usize i = 0u; i < numElems; ++i) {
            if (auto c = arr.cell(i)) {
                cells::atMut(result, i) = matArrayToValue(*c, mr);
            }
        }
        return result;
    }

    if (arr.kind == keel::matfile::MatClass::Struct) {
        Value result;
        if (numElems == 1u && shape.ndims() <= 2) {
            result = structs::create(mr);
        } else if (shape.ndims() <= 2) {
            result = structs::createArray(shape.rows(), shape.cols(), mr);
        } else {
            result = structs::createArray(0u, 0u, mr);
            resizeND(result, d, nd, mr);
        }
        const auto fnames = arr.field_names();
        for (keel::usize fi = 0u; fi < fnames.size(); ++fi) {
            if (numElems == 0u) {
                structs::setFieldAll(result, fnames[fi], Value{});
            } else {
                for (keel::usize ei = 0u; ei < numElems; ++ei) {
                    if (auto fv = arr.field(ei, fi)) {
                        structs::setField(result, ei, fnames[fi], matArrayToValue(*fv, mr));
                    }
                }
            }
        }
        return result;
    }

    if (arr.kind == keel::matfile::MatClass::Object) {
        auto *res = mr ? mr : keel::default_allocator();
        const keel::String className = keel::String::from(arr.object_class_name(), res);
        if (className == "numkit_string") {
            const auto charsOpt = arr.field("chars", 0u);
            const auto missOpt = arr.field("missing", 0u);
            if (charsOpt) {
                const auto &cArr = *charsOpt;
                const keel::i32 cNd = cArr.rank() < 2u ? 2 : keel::as<keel::i32>(cArr.rank());
                keel::usize cd[Dims::kMaxRank];
                for (keel::i32 i = 0; i < cNd; ++i)
                    cd[i] = (keel::as<keel::usize>(i) < cArr.rank()) ? cArr.dims[keel::as<keel::usize>(i)] : keel::usize{1u};
                Value out = strings::arrayND(cd, cNd, mr);
                for (keel::usize i = 0u; i < out.numel(); ++i) {
                    if (missOpt && i < missOpt->data.size() && missOpt->data[i] != 0u)
                        strings::setMissing(out, i);
                    else if (auto ce = cArr.cell(i))
                        strings::elemSet(out, i, matArrayToValue(*ce, mr).asStringRef());
                }
                return out;
            }
        }
        const auto fnames = arr.field_names();
        if (numElems == 0u) {
            return objects::createArray(className, shape, keel::Array<keel::Arc<ObjectState>>(res), false, mr);
        }
        if (numElems == 1u && shape.ndims() <= 2) {
            auto st = keel::make_arc_in<ObjectState>(res, res);
            for (keel::usize fi = 0u; fi < fnames.size(); ++fi) {
                if (auto fv = arr.field(0u, fi)) {
                    st->props.put(fnames[fi].clone(res), matArrayToValue(*fv, mr));
                }
            }
            return objects::create(className, keel::move(st), false, mr);
        }
        keel::Array<keel::Arc<ObjectState>> states(res);
        states.reserve(numElems);
        for (keel::usize ei = 0u; ei < numElems; ++ei) {
            auto st = keel::make_arc_in<ObjectState>(res, res);
            for (keel::usize fi = 0u; fi < fnames.size(); ++fi) {
                if (auto fv = arr.field(ei, fi)) {
                    st->props.put(fnames[fi].clone(res), matArrayToValue(*fv, mr));
                }
            }
            states.push_back(keel::move(st));
        }
        return objects::createArray(className, shape, keel::move(states), false, mr);
    }

    if (arr.kind == keel::matfile::MatClass::Sparse)
        return detail::matArrayToSparseValue(arr, shape.rows(), shape.cols(), mr);

    if (arr.kind == keel::matfile::MatClass::Char) {
        const auto u16s = arr.as_utf16();
        if (shape.ndims() == 2 && shape.rows() == 1u) {
            bool nonAscii = false;
            for (keel::usize i = 0u; i < u16s.size(); ++i) {
                if (u16s[i] >= 0x80u) {
                    nonAscii = true;
                    break;
                }
            }
            if (nonAscii) return Value::fromString(arr.to_utf8(mr), mr);
        }
        Value result = createMatrix(shape, ValueType::CHAR, mr);
        char *out = result.dataMut<char>();
        const keel::usize n = keel::min(numElems, u16s.size());
        for (keel::usize i = 0u; i < n; ++i) out[i] = keel::as<char>(u16s[i] & 0xFFu);
        return result;
    }

    if (arr.is_complex) {
        if (arr.kind == keel::matfile::MatClass::Single) {
            Value result = createMatrix(shape, ValueType::COMPLEX_SINGLE, mr);
            if (numElems > 0u) {
                if (arr.as_f32().size() >= numElems) {
                    keel::discard(arr.to_c32_into(keel::MutArrayRef<keel::c32>(result.dataMut<keel::c32>(), numElems)));
                } else {
                    const keel::ArrayRef<keel::f32> re = arr.as_f32();
                    const keel::ArrayRef<keel::f32> im = arr.imag_f32();
                    keel::c32 *cdata = result.dataMut<keel::c32>();
                    for (keel::usize i = 0u; i < re.size(); ++i) {
                        cdata[i] = keel::c32(re[i], (i < im.size()) ? im[i] : 0.0f);
                    }
                }
            }
            return result;
        }
        Value result = createComplexMatrix(shape, mr);
        auto *cdata = result.dataMut<keel::c64>();
        for (keel::usize i = 0u; i < numElems; ++i) {
            cdata[i] = keel::c64(readMatScalarAsDouble(arr, arr.data, i),
                                 readMatScalarAsDouble(arr, arr.imag_data, i));
        }
        return result;
    }

    const ValueType vt = matClassToValueType(arr.kind);
    Value result = createMatrix(shape, vt, mr);
    const keel::MutByteRef dstBytes = result.byteViewMut();
    const keel::usize copyBytes = keel::min(dstBytes.size(), arr.data.size());
    if (copyBytes > 0u) {
        keel::mem_copy(dstBytes.data(), arr.data.data(), copyBytes);
    }
    return result;
}

keel::matfile::MatVersion toMatVersion(keel::i32 v) noexcept
{
    if (v == 4) return keel::matfile::MatVersion::V4;
    if (v == 7) return keel::matfile::MatVersion::V7;
    if (v == 73) return keel::matfile::MatVersion::V73;
    return keel::matfile::MatVersion::V6;
}

void writeMatResolved(const FsContext::ResolvedPath &resolved,
                      keel::Array<keel::matfile::MatVar> &vars,
                      keel::matfile::MatVersion targetVer,
                      bool noCompression,
                      keel::Allocator *mr)
{
    keel::matfile::MatWriteOptions opts;
    opts.version = targetVer;
    if (noCompression) opts.compression_level = 0;

    auto encoded = keel::matfile::encode(
        keel::ArrayRef<keel::matfile::MatVar>(vars.data(), vars.size()),
        opts,
        mr);
    if (!encoded.is_ok()) {
        throw Error("save: failed to encode .mat file");
    }

    const auto &buf = encoded.value();
    resolved.fs->writeFileBytes(
        resolved.path,
        keel::StringRef(reinterpret_cast<const char *>(buf.data()), buf.size()));
}

void mergeExistingMatIfAppend(const FsContext::ResolvedPath &resolved,
                              bool appendMode,
                              bool explicitVersion,
                              keel::matfile::MatVersion &targetVer,
                              keel::Array<keel::matfile::MatVar> &vars,
                              keel::Allocator *mr)
{
    if (!appendMode || !resolved.fs->exists(resolved.path.as_ref())) return;
    try {
        const keel::String existingBytes = resolved.fs->readFileBytes(resolved.path);
        keel::matfile::MatReadOptions ropts;
        ropts.max_rank = keel::as<keel::usize>(Dims::kMaxRank);
        auto prev = keel::matfile::decode(
            keel::ByteRef(reinterpret_cast<const keel::u8 *>(existingBytes.data()), existingBytes.size()),
            ropts, mr);
        if (prev.is_ok()) {
            if (!explicitVersion) targetVer = prev->version;
            vars = keel::move(prev->vars);
        }
    } catch (...) {
    }
}

void upsertMatVar(keel::Array<keel::matfile::MatVar> &vars,
                  keel::StringRef nm,
                  const Value &val,
                  keel::Allocator *mr)
{
    keel::matfile::MatArray encodedVal = valueToMatArray(val, mr);
    for (keel::usize k = 0u; k < vars.size(); ++k) {
        if (vars[k].name.as_ref() == nm) {
            vars[k].value = keel::move(encodedVal);
            return;
        }
    }
    vars.push_back(keel::matfile::MatVar(keel::String::from(nm, mr), keel::move(encodedVal)));
}

keel::UniquePtr<keel::ByteReader> openMatReaderResolved(const FsContext::ResolvedPath &resolved)
{
    keel::UniquePtr<keel::ByteReader> reader;
    try {
        reader = resolved.fs->openRead(resolved.path);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("load: {}", e.what()));
    }
    if (!reader || reader->size() < 8u)
        throw Error("load: file too short or empty");
    return reader;
}

template <typename NameSliceT, typename EmitFn>
void loadSelectiveMatResolved(const FsContext::ResolvedPath &resolved,
                              NameSliceT varnames,
                              keel::Allocator *mr,
                              EmitFn &&emitVar)
{
    auto reader = openMatReaderResolved(resolved);
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::matfile::MatReadOptions opts;
    opts.max_rank = keel::as<keel::usize>(Dims::kMaxRank);

    auto toc = keel::matfile::read_toc(*reader, opts, scratch.allocator());
    if (!toc.is_ok())
        throw Error("load: invalid or corrupted .mat file");

    for (keel::usize i = 0u; i < toc->vars.size(); ++i) {
        const auto &entry = toc->vars[i];
        if (entry.name.empty()) continue;
        bool requested = false;
        for (const auto &req : varnames) {
            if (keel::StringRef(req) == entry.name.as_ref()) {
                requested = true;
                break;
            }
        }
        if (!requested) continue;
        bool shadowedLater = false;
        for (keel::usize j = i + 1u; j < toc->vars.size(); ++j) {
            if (toc->vars[j].name.as_ref() == entry.name.as_ref()) {
                shadowedLater = true;
                break;
            }
        }
        if (shadowedLater) continue;

        keel::ArenaTemp varScratch = keel::get_scratch(mr);
        auto decodedVar = keel::matfile::read_variable(*reader, *toc, entry, opts, varScratch.allocator());
        if (!decodedVar.is_ok())
            throw Error("load: invalid or corrupted .mat variable");
        emitVar(decodedVar->name.as_ref(), matArrayToValue(decodedVar->value, mr));
    }
}

keel::matfile::MatFile decodeMatResolved(const FsContext::ResolvedPath &resolved,
                                         keel::Allocator *mr)
{
    keel::String bytes;
    try {
        bytes = resolved.fs->readFileBytes(resolved.path);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("load: {}", e.what()));
    }

    if (bytes.size() < 8u)
        throw Error("load: file too short or empty");

    keel::matfile::MatReadOptions opts;
    opts.max_rank = keel::as<keel::usize>(Dims::kMaxRank);

    auto decoded = keel::matfile::decode(
        keel::ByteRef(reinterpret_cast<const keel::u8 *>(bytes.data()), bytes.size()),
        opts,
        mr);
    if (!decoded.is_ok()) {
        throw Error("load: invalid or corrupted .mat file");
    }
    return keel::move(decoded.value());
}

} // namespace

void saveMat(const Value &varsStruct, keel::StringRef filename, keel::i32 matVersion,
             bool noCompression, bool appendMode, FsContext *fs, keel::Allocator *mr)
{
    if (!varsStruct.isStruct() || varsStruct.numel() != 1u) {
        throw Error("saveMat: first argument must be a scalar struct",
                    0, 0, "saveMat", "", "nk:saveMat:badStruct");
    }
    const FsContext &fsc = detail::effectiveFs(fs);
    const auto resolved = fsc.resolvePath(filename);
    if (!resolved.fs)
        throw Error(keel::format("save: cannot resolve '{}'", filename));

    keel::Array<keel::matfile::MatVar> vars(mr);
    keel::matfile::MatVersion targetVer = toMatVersion(matVersion);
    mergeExistingMatIfAppend(resolved, appendMode, true, targetVer, vars, mr);

    const auto fnames = structs::fieldNamesInOrder(varsStruct);
    for (const auto &fn : fnames)
        upsertMatVar(vars, fn.as_ref(), structs::field(varsStruct, fn), mr);

    writeMatResolved(resolved, vars, targetVer, noCompression, mr);
}

Value loadMat(keel::StringRef filename, keel::ArrayRef<keel::StringRef> varnames,
              FsContext *fs, keel::Allocator *mr)
{
    Value asStruct = structs::create(mr);
    const auto resolved = detail::effectiveFs(fs).resolvePath(filename);
    if (!resolved.fs) throw Error(keel::format("load: cannot resolve '{}'", filename));
    if (!varnames.empty()) {
        loadSelectiveMatResolved(resolved, varnames, mr, [&](keel::StringRef name, Value val) {
            structs::setField(asStruct, 0u, name, keel::move(val));
        });
        return asStruct;
    }
    const auto file = decodeMatResolved(resolved, mr);
    for (keel::usize i = 0u; i < file.vars.size(); ++i) {
        if (!file.vars[i].name.empty())
            structs::setField(asStruct, 0u, file.vars[i].name, matArrayToValue(file.vars[i].value, mr));
    }
    return asStruct;
}

namespace detail {

struct SaveMatFlags {
    keel::i32 matVersion = 5;
    bool explicitVersion = false;
    bool noCompression = false;
    bool appendMode = false;
    keel::String structVarName;
};

void saveMatCtx(PluginContext *ctx, Environment *env,
                keel::StringRef filename,
                keel::ArrayRef<keel::String> varnames,
                const SaveMatFlags &flags)
{
    auto resolved = resolveWithCtx(ctx, filename);
    if (!resolved.fs) throw Error(keel::format("save: cannot resolve '{}'", filename));
    keel::Allocator *mr = ctx ? ctx->allocator() : nullptr;
    keel::Array<keel::matfile::MatVar> vars(mr);
    keel::matfile::MatVersion targetVer = toMatVersion(flags.matVersion);
    mergeExistingMatIfAppend(resolved, flags.appendMode, flags.explicitVersion, targetVer, vars, mr);

    if (!flags.structVarName.empty()) {
        const Value *sv = ctx ? ctx->getEnvVar(env, flags.structVarName.as_ref()) : nullptr;
        if (!sv || !sv->isStruct() || sv->numel() != 1u)
            throw Error(keel::format("save: '{}' is not a scalar struct", flags.structVarName));
        if (varnames.empty()) {
            for (const auto &fn : structs::fieldNamesInOrder(*sv))
                upsertMatVar(vars, fn.as_ref(), structs::field(*sv, fn), mr);
        } else {
            for (const auto &fn : varnames) {
                if (!structs::hasField(*sv, fn)) throw Error(keel::format("save: field '{}' not found", fn));
                upsertMatVar(vars, fn.as_ref(), structs::field(*sv, fn), mr);
            }
        }
    } else if (varnames.empty()) {
        if (ctx) ctx->forEachEnvVar(env, [&](keel::StringRef nm, const Value &val) { upsertMatVar(vars, nm, val, mr); });
    } else {
        for (const auto &nm : varnames) {
            const Value *v = ctx ? ctx->getEnvVar(env, nm.as_ref()) : nullptr;
            if (!v) throw Error(keel::format("save: variable '{}' not found", nm));
            upsertMatVar(vars, nm.as_ref(), *v, mr);
        }
    }
    writeMatResolved(resolved, vars, targetVer, flags.noCompression, mr);
}

void loadMatCtx(PluginContext *ctx, Environment *env,
                keel::StringRef filename,
                keel::ArrayRef<keel::String> varnames,
                keel::MutArrayRef<Value> outs)
{
    keel::Allocator *mr = ctx ? ctx->allocator() : nullptr;
    auto resolved = resolveWithCtx(ctx, filename);
    if (!resolved.fs) throw Error(keel::format("load: cannot resolve '{}'", filename));

    Value asStruct;
    if (!outs.empty()) asStruct = structs::create(mr);
    auto emitVar = [&](keel::StringRef name, Value val) {
        if (!outs.empty()) {
            structs::setField(asStruct, 0u, name, keel::move(val));
        } else if (ctx) {
            ctx->setEnvVar(env, name, val);
            ctx->assignToCaller(0, name, keel::move(val));
        }
    };
    if (!varnames.empty()) {
        loadSelectiveMatResolved(resolved, varnames, mr, emitVar);
    } else {
        const auto file = decodeMatResolved(resolved, mr);
        for (keel::usize i = 0u; i < file.vars.size(); ++i) {
            if (!file.vars[i].name.empty())
                emitVar(file.vars[i].name, matArrayToValue(file.vars[i].value, mr));
        }
    }
    if (!outs.empty()) outs[0] = keel::move(asStruct);
}

} // namespace detail

} // namespace numkit::io
