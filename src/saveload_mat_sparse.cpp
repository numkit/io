// src/saveload_mat_sparse.cpp
//
// Binary .mat sparse serialization and deserialization over keel::matfile.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/complex.h>
#include <keel/matfile.h>
#include <keel/memory.h>
#include <keel/smart_ptr.h>

#include <numkit/value/sparse_ops.hpp>

namespace numkit::io::detail {

keel::matfile::MatArray sparseToMatArray(const Value &v, keel::Allocator *alloc)
{
    keel::Allocator *a = alloc ? alloc : keel::default_allocator();
    const SparseData *sd = SparseValueAccess::constData(v);
    const keel::usize m = v.dims().rows();
    const keel::usize n = v.dims().cols();

    const bool isComplex = sd && sd->isComplex();
    keel::matfile::MatArray out(a);
    out.kind = keel::matfile::MatClass::Sparse;
    out.is_complex = isComplex;
    out.dims.resize(2u);
    out.dims[0] = m;
    out.dims[1] = n;
    out.composite = keel::make_unique_in<keel::matfile::MatComposite>(a, a);

    keel::usize nnz = 0u;
    if (sd && sd->isComplex()) {
        nnz = sd->complexMat().values.size();
        out.composite->sparse_jc.resize(n + 1u);
        for (keel::usize j = 0u; j <= n; ++j)
            out.composite->sparse_jc[j] = keel::as<keel::u32>(sd->complexMat().col_ptr[j]);
        out.composite->sparse_ir.resize(nnz);
        out.data.resize(nnz * sizeof(keel::f64));
        out.imag_data.resize(nnz * sizeof(keel::f64));
        for (keel::usize k = 0u; k < nnz; ++k) {
            out.composite->sparse_ir[k] = keel::as<keel::u32>(sd->complexMat().row_idx[k]);
            keel::f64 re = sd->complexMat().values[k].real();
            keel::f64 im = sd->complexMat().values[k].imag();
            keel::mem_copy(out.data.data() + k * sizeof(keel::f64), &re, sizeof(keel::f64));
            keel::mem_copy(out.imag_data.data() + k * sizeof(keel::f64), &im, sizeof(keel::f64));
        }
    } else {
        auto md = SparseValueAccess::asDouble(v, a);
        nnz = md.values.size();
        out.composite->sparse_jc.resize(n + 1u);
        for (keel::usize j = 0u; j <= n; ++j)
            out.composite->sparse_jc[j] = keel::as<keel::u32>(md.col_ptr[j]);
        out.composite->sparse_ir.resize(nnz);
        out.data.resize(nnz * sizeof(keel::f64));
        for (keel::usize k = 0u; k < nnz; ++k) {
            out.composite->sparse_ir[k] = keel::as<keel::u32>(md.row_idx[k]);
            keel::f64 re = md.values[k];
            keel::mem_copy(out.data.data() + k * sizeof(keel::f64), &re, sizeof(keel::f64));
        }
    }
    const keel::usize nzmax = v.sparseNzmax();
    out.composite->sparse_nzmax = keel::max<keel::usize>(keel::max(nnz, nzmax), 1u);
    return out;
}

Value matArrayToSparseValue(const keel::matfile::MatArray &arr, keel::usize nrows,
                             keel::usize ncols, keel::Allocator *mr)
{
    keel::Allocator *a = mr ? mr : keel::default_allocator();
    if (!arr.composite || arr.composite->sparse_jc.size() < ncols + 1u) {
        return SparseValueAccess::makeDouble(
            keel::sparse::SparseMatrix<keel::f64>(nrows, ncols, a), 0u, a);
    }

    const auto &jc = arr.composite->sparse_jc;
    const auto &ir = arr.composite->sparse_ir;
    const keel::usize nz = keel::min<keel::usize>(keel::as<keel::usize>(jc[ncols]), ir.size());

    keel::Array<keel::i64> colPtr(a);
    colPtr.resize(ncols + 1u);
    for (keel::usize j = 0u; j <= ncols; ++j)
        colPtr[j] = keel::as<keel::i64>(jc[j]);

    keel::Array<keel::i64> rowIdx(a);
    rowIdx.resize(nz);
    for (keel::usize k = 0u; k < nz; ++k)
        rowIdx[k] = keel::as<keel::i64>(ir[k]);

    const auto *reBytes = arr.data.data();
    const bool isLogicalBytes = (nz > 0u && arr.data.size() == nz && !arr.is_complex);
    if (isLogicalBytes) {
        keel::Array<keel::u8> lvals(a);
        lvals.resize(nz);
        for (keel::usize k = 0u; k < nz; ++k)
            lvals[k] = (reBytes[k] != 0u) ? 1u : 0u;
        return SparseValueAccess::makeLogical(
            SparseValueAccess::unwrap(
                keel::sparse::from_csc(nrows, ncols, colPtr.as_ref(), rowIdx.as_ref(), lvals.as_ref(), true, a), "load"),
            arr.composite->sparse_nzmax, a);
    }
    const keel::usize nRe = arr.data.size() / sizeof(keel::f64);
    if (arr.is_complex) {
        const auto *imBytes = arr.imag_data.data();
        const keel::usize nIm = arr.imag_data.size() / sizeof(keel::f64);
        keel::Array<keel::c64> vals(a);
        vals.resize(nz);
        for (keel::usize k = 0u; k < nz; ++k) {
            keel::f64 r = 0.0, im = 0.0;
            if (k < nRe) keel::mem_copy(&r, reBytes + k * sizeof(keel::f64), sizeof(keel::f64));
            if (k < nIm) keel::mem_copy(&im, imBytes + k * sizeof(keel::f64), sizeof(keel::f64));
            vals[k] = keel::c64(r, im);
        }
        return SparseValueAccess::makeComplex(
            SparseValueAccess::unwrap(
                keel::sparse::from_csc(nrows, ncols, colPtr.as_ref(), rowIdx.as_ref(), vals.as_ref(), true, a), "load"),
            arr.composite->sparse_nzmax, a);
    }

    keel::Array<keel::f64> vals(a);
    vals.resize(nz);
    for (keel::usize k = 0u; k < nz; ++k) {
        keel::f64 r = 0.0;
        if (k < nRe) keel::mem_copy(&r, reBytes + k * sizeof(keel::f64), sizeof(keel::f64));
        vals[k] = r;
    }
    return SparseValueAccess::makeDouble(
        SparseValueAccess::unwrap(
            keel::sparse::from_csc(nrows, ncols, colPtr.as_ref(), rowIdx.as_ref(), vals.as_ref(), true, a), "load"),
        arr.composite->sparse_nzmax, a);
}

} // namespace numkit::io::detail
