// src/fileio.cpp
//
// Low-level file I/O (fopen / fclose / fgetl / fgets / feof / ferror /
// ftell / fseek / frewind / fread / fwrite) over numkit::FsContext.

#include "io_internal.hpp"

#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/text_format.hpp>

namespace numkit::io {

namespace {

struct PrecisionInfo {
    keel::i32 first;
    keel::usize second;
    ValueType srcType = ValueType::DOUBLE;
    ValueType outType = ValueType::DOUBLE;
    keel::usize blockCount = 1u;
};

struct SinglePrecisionToken {
    keel::i32 kind;
    keel::usize bytes;
    ValueType type;
};

keel::Optional<SinglePrecisionToken> parsePrecisionToken(keel::StringRef raw)
{
    keel::StringRef s = raw.trim();
    if (s.is_one_of_ignore_ascii_case({"char", "char*1"}))
        return SinglePrecisionToken{0, 1u, ValueType::CHAR};
    if (s.is_one_of_ignore_ascii_case({"uint8", "uchar", "unsigned char"}))
        return SinglePrecisionToken{0, 1u, ValueType::UINT8};
    if (s.is_one_of_ignore_ascii_case({"int8", "schar", "signed char", "integer*1"}))
        return SinglePrecisionToken{1, 1u, ValueType::INT8};
    if (s.is_one_of_ignore_ascii_case({"uint16", "ushort", "unsigned short"}))
        return SinglePrecisionToken{0, 2u, ValueType::UINT16};
    if (s.is_one_of_ignore_ascii_case({"int16", "short", "integer*2"}))
        return SinglePrecisionToken{1, 2u, ValueType::INT16};
    if (s.is_one_of_ignore_ascii_case({"uint32", "uint", "unsigned int", "ulong", "unsigned long"}))
        return SinglePrecisionToken{0, 4u, ValueType::UINT32};
    if (s.is_one_of_ignore_ascii_case({"int32", "int", "long", "integer*4"}))
        return SinglePrecisionToken{1, 4u, ValueType::INT32};
    if (s.equals_ignore_ascii_case("uint64"))
        return SinglePrecisionToken{0, 8u, ValueType::UINT64};
    if (s.is_one_of_ignore_ascii_case({"int64", "integer*8"}))
        return SinglePrecisionToken{1, 8u, ValueType::INT64};
    if (s.is_one_of_ignore_ascii_case({"single", "float", "float32", "real*4"}))
        return SinglePrecisionToken{2, 4u, ValueType::SINGLE};
    if (s.is_one_of_ignore_ascii_case({"double", "float64", "real*8"}))
        return SinglePrecisionToken{2, 8u, ValueType::DOUBLE};
    return keel::kNullOpt;
}

keel::Optional<PrecisionInfo> parsePrecision(keel::StringRef raw)
{
    keel::StringRef s = raw.trim();
    if (s.empty())
        return keel::kNullOpt;

    keel::StringRef lhs = s;
    keel::StringRef rhs{};
    const keel::usize arrow = s.find("=>");
    if (arrow != keel::kInvalidIndex) {
        lhs = s.substr(0u, arrow).trim();
        rhs = s.substr(arrow + 2u).trim();
        if (rhs.empty())
            return keel::kNullOpt;
    }

    bool starShorthand = false;
    if (!lhs.empty() && lhs[0] == '*') {
        starShorthand = true;
        lhs = lhs.substr(1u).trim();
    }

    keel::usize blockCount = 1u;
    const keel::usize starPos = lhs.find('*');
    if (starPos != keel::kInvalidIndex && starPos > 0u) {
        const keel::StringRef prefix = lhs.substr(0u, starPos).trim();
        if (!prefix.empty() && keel::is_ascii_digit(prefix[0])) {
            if (auto parsed = keel::parse_u64(prefix); parsed.is_ok()) {
                if (parsed.value() == 0u)
                    return keel::kNullOpt;
                blockCount = keel::as<keel::usize>(parsed.value());
                lhs = lhs.substr(starPos + 1u).trim();
                if (!lhs.empty() && lhs[0] == '*') {
                    starShorthand = true;
                    lhs = lhs.substr(1u).trim();
                }
            }
        }
    }

    const auto srcTok = parsePrecisionToken(lhs);
    if (!srcTok)
        return keel::kNullOpt;

    ValueType outType = ValueType::DOUBLE;
    if (arrow != keel::kInvalidIndex) {
        const auto dstTok = parsePrecisionToken(rhs);
        if (!dstTok)
            return keel::kNullOpt;
        outType = dstTok->type;
    } else if (starShorthand) {
        outType = srcTok->type;
    }

    return PrecisionInfo{srcTok->kind, srcTok->bytes, srcTok->type, outType, blockCount};
}

bool parseEndian(keel::StringRef raw, const char *fn)
{
    if (raw.is_one_of_ignore_ascii_case({"b", "ieee-be", "ieee-be.l64"}))
        return true;
    if (raw.is_one_of_ignore_ascii_case({"l", "ieee-le", "ieee-le.l64", "n", "native"}))
        return false;
    throw Error(keel::format("{}: unsupported machine format '{}'", fn, raw));
}

void byteSwap(char *p, keel::usize n) noexcept
{
    keel::reverse(p, p + n);
}

FsContext::OpenFile *requireReadFid(FsContext &fs, const Value &fidVal, const char *fn)
{
    if (!fidVal.isScalar())
        throw Error(keel::format("{}: file identifier required", fn));
    const keel::i32 fid = keel::as<keel::i32>(fidVal.toScalar());
    auto *f = fs.findFile(fid);
    if (!f || !f->forRead)
        throw Error(keel::format("{}: invalid file identifier", fn));
    return f;
}

} // namespace

void fopen(const Value &filename, keel::ArrayRef<Value> opts, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 4u, "fopen");
    FsContext &fsc = detail::requireMutFs(fs, "fopen");
    if (!filename.isText())
        throw Error("fopen: filename must be a char array");

    if (opts.empty() && filename.toString() == "all") {
        auto ids = fsc.openFileIds();
        if (!outs.empty()) {
            if (ids.empty()) {
                outs[0] = Value::matrix(1u, 0u, ValueType::DOUBLE, mr);
            } else {
                auto row = Value::matrix(1u, ids.size(), ValueType::DOUBLE, mr);
                keel::f64 *d = row.doubleDataMut();
                for (keel::usize i = 0u; i < ids.size(); ++i)
                    d[i] = keel::as<keel::f64>(ids[i]);
                outs[0] = keel::move(row);
            }
        }
        return;
    }

    const keel::String path = filename.toString();
    const keel::String mode = (!opts.empty() && opts[0].isText())
                                  ? opts[0].toString()
                                  : keel::String::from("r");
    bool be = false;
    if (opts.size() >= 2u && opts[1].isText()) {
        be = parseEndian(opts[1].toString().as_ref(), "fopen");
    }
    const keel::i32 fid = fsc.openFile(path.as_ref(), mode.as_ref());
    if (fid >= 0 && be) {
        if (auto *f = fsc.findFile(fid))
            f->mode.append(";be");
    }
    if (!outs.empty())
        outs[0] = Value::scalar(keel::as<keel::f64>(fid), mr);
    if (outs.size() > 1u)
        outs[1] = Value::fromString(fid < 0 ? fsc.lastFopenError().as_ref() : keel::StringRef(""), mr);
}

Value fclose(const Value &fid, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "fclose");
    if (fid.isText() && fid.toString() == "all") {
        fsc.closeAllFiles();
        return Value::scalar(0.0, mr);
    }
    if (!fid.isScalar())
        throw Error("fclose: argument must be a numeric fid or 'all'");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    const bool ok = fsc.closeFile(id);
    return Value::scalar(ok ? 0.0 : -1.0, mr);
}

Value fgetl(const Value &fid, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "fgetl");
    auto *f = requireReadFid(fsc, fid, "fgetl");

    if (f->cursor >= f->buffer.size()) {
        f->lastError = keel::String::from("End of file reached.");
        return Value::scalar(-1.0, mr);
    }
    const keel::usize start = f->cursor;
    const keel::usize nl = f->buffer.find('\n', start);
    const keel::usize end = (nl == keel::kInvalidIndex) ? f->buffer.size() : nl;
    keel::usize trimEnd = end;
    if (trimEnd > start && f->buffer[trimEnd - 1u] == '\r')
        --trimEnd;
    const keel::StringRef line = f->buffer.substr(start, trimEnd - start);
    f->cursor = (nl == keel::kInvalidIndex) ? f->buffer.size() : nl + 1u;
    return Value::fromString(line, mr);
}

Value fgets(const Value &fid, const Value &nchar, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "fgets");
    auto *f = requireReadFid(fsc, fid, "fgets");

    if (f->cursor >= f->buffer.size()) {
        f->lastError = keel::String::from("End of file reached.");
        return Value::scalar(-1.0, mr);
    }
    const keel::usize start = f->cursor;
    const keel::usize remaining = f->buffer.size() - start;
    const keel::usize maxChars = (!nchar.isUnset() && nchar.isScalar())
                                     ? keel::as<keel::usize>(nchar.toScalar())
                                     : remaining;
    const keel::usize nlPos = f->buffer.find('\n', start);
    keel::usize end;
    if (nlPos != keel::kInvalidIndex && nlPos < start + maxChars)
        end = nlPos + 1u;
    else
        end = keel::min(start + maxChars, f->buffer.size());
    const keel::StringRef line = f->buffer.substr(start, end - start);
    f->cursor = end;
    return Value::fromString(line, mr);
}

Value feof(const Value &fid, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "feof");
    if (!fid.isScalar())
        throw Error("feof: file identifier required");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f)
        throw Error("feof: invalid file identifier");
    return Value::logicalScalar(f->cursor >= f->buffer.size(), mr);
}

void ferror(const Value &fid, const Value &opt, FsContext *fs,
            keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "ferror");
    if (!fid.isScalar())
        throw Error("ferror: file identifier required");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f)
        throw Error("ferror: invalid file identifier");

    const bool clear = !opt.isUnset() && opt.isText() && opt.toString() == "clear";
    const keel::String msg = f->lastError.clone(mr);
    if (clear)
        f->lastError.clear();

    if (!outs.empty())
        outs[0] = Value::fromString(msg.as_ref(), mr);
    if (outs.size() > 1u)
        outs[1] = Value::scalar(msg.empty() ? 0.0 : -1.0, mr);
}

Value ftell(const Value &fid, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "ftell");
    if (!fid.isScalar())
        throw Error("ftell: file identifier required");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f)
        return Value::scalar(-1.0, mr);
    const keel::usize pos = f->forWrite ? f->buffer.size() : f->cursor;
    return Value::scalar(keel::as<keel::f64>(pos), mr);
}

Value fseek(const Value &fid, const Value &offset, const Value &origin, FsContext *fs, keel::Allocator *mr)
{
    FsContext &fsc = detail::requireMutFs(fs, "fseek");
    if (!fid.isScalar() || !offset.isScalar())
        return Value::scalar(-1.0, mr);

    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f || !f->forRead)
        return Value::scalar(-1.0, mr);

    const keel::i64 off = keel::as<keel::i64>(offset.toScalar());

    enum { BOF, COF, EOFO } orig = BOF;
    if (!origin.isUnset()) {
        if (origin.isText()) {
            const keel::String o = origin.toString();
            if (o == "bof") orig = BOF;
            else if (o == "cof") orig = COF;
            else if (o == "eof") orig = EOFO;
            else return Value::scalar(-1.0, mr);
        } else if (origin.isScalar()) {
            const keel::i32 o = keel::as<keel::i32>(origin.toScalar());
            if (o == -1) orig = BOF;
            else if (o == 0) orig = COF;
            else if (o == 1) orig = EOFO;
            else return Value::scalar(-1.0, mr);
        } else {
            return Value::scalar(-1.0, mr);
        }
    }

    keel::i64 base = 0;
    if (orig == BOF) base = 0;
    else if (orig == COF) base = keel::as<keel::i64>(f->cursor);
    else base = keel::as<keel::i64>(f->buffer.size());

    const keel::i64 target = base + off;
    if (target < 0 || keel::as<keel::usize>(target) > f->buffer.size())
        return Value::scalar(-1.0, mr);

    f->cursor = keel::as<keel::usize>(target);
    return Value::scalar(0.0, mr);
}

void frewind(const Value &fid, FsContext *fs, keel::Allocator *)
{
    FsContext &fsc = detail::requireMutFs(fs, "frewind");
    if (!fid.isScalar())
        throw Error("frewind: file identifier required");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f || !f->forRead)
        throw Error("frewind: invalid file identifier");
    f->cursor = 0u;
}

void fread(const Value &fid, keel::ArrayRef<Value> opts, FsContext *fs,
           keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    argcheck::checkNargin(1u + opts.size(), 1u, 5u, "fread");
    FsContext &fsc = detail::requireMutFs(fs, "fread");
    auto *f = requireReadFid(fsc, fid, "fread");

    SizeSpec sz{SizeSpec::Kind::Flat, keel::Limits<keel::usize>::kMax, 0u, 0u};
    if (!opts.empty())
        sz = parseReadSize(opts[0], "fread");

    keel::String precStr = keel::String::from("uint8");
    if (opts.size() >= 2u) {
        if (!opts[1].isText())
            throw Error("fread: precision must be a char array");
        precStr = opts[1].toString();
    }
    const auto precOpt = parsePrecision(precStr.as_ref());
    if (!precOpt)
        throw Error(keel::format("fread: unsupported precision '{}'", precStr));
    const keel::i32 kind = precOpt->first;
    const keel::usize bsize = precOpt->second;
    const ValueType srcType = precOpt->srcType;
    const ValueType outType = precOpt->outType;
    const keel::usize blockCount = keel::max<keel::usize>(1u, precOpt->blockCount);

    keel::usize skip = 0u;
    bool be = (f->mode.find(";be") != keel::kInvalidIndex);
    if (opts.size() >= 3u) {
        if (opts[2].isText()) {
            be = parseEndian(opts[2].toString().as_ref(), "fread");
        } else if (opts[2].isScalar() || opts[2].isEmpty()) {
            if (opts[2].isScalar())
                skip = keel::as<keel::usize>(keel::max(0.0, opts[2].toScalar()));
        } else {
            throw Error("fread: machine format must be a char array");
        }
    }
    if (opts.size() >= 4u) {
        if (!opts[3].isText())
            throw Error("fread: machine format must be a char array");
        be = parseEndian(opts[3].toString().as_ref(), "fread");
    }

    const keel::usize available = f->buffer.size() - f->cursor;
    const keel::usize blockDataBytes = blockCount * bsize;
    const keel::usize blockStride = blockDataBytes + skip;
    keel::usize maxElems = 0u;
    if (available >= bsize) {
        if (skip == 0u) {
            maxElems = available / bsize;
        } else {
            const keel::usize fullBlocks = available / blockStride;
            const keel::usize remBytes = available % blockStride;
            const keel::usize tailElems = keel::min(blockCount, remBytes / bsize);
            maxElems = fullBlocks * blockCount + tailElems;
        }
    }
    const keel::usize n = keel::min(sz.limit, maxElems);
    if (sz.limit != keel::Limits<keel::usize>::kMax && n < sz.limit)
        f->lastError = keel::String::from("End of file reached.");

    keel::usize outRows = 0u;
    keel::usize outCols = 0u;
    if (!sz.matrix()) {
        outRows = (n == 0u) ? 0u : n;
        outCols = (n == 0u) ? 0u : 1u;
    } else {
        outRows = sz.rows;
        outCols = (sz.cols == keel::Limits<keel::usize>::kMax)
                      ? (sz.rows == 0u ? 0u : (n + sz.rows - 1u) / sz.rows)
                      : sz.cols;
    }
    const keel::usize totalSlots = outRows * outCols;
    Value out = (n == totalSlots)
                    ? Value::matrixUninit(outRows, outCols, outType, mr)
                    : Value::matrix(outRows, outCols, outType, mr);

    if (n > 0u) {
        const char *bufBase = f->buffer.data() + f->cursor;
        if (skip == 0u && (!be || bsize == 1u) && outType == srcType) {
            keel::mem_copy(out.rawDataMut(), bufBase, n * bsize);
        } else {
            auto byteOffsetOf = [&](keel::usize i) noexcept -> keel::usize {
                if (skip == 0u) return i * bsize;
                const keel::usize blk = i / blockCount;
                const keel::usize rem = i % blockCount;
                return blk * blockStride + rem * bsize;
            };
            auto readRawSample = [&](keel::usize i, keel::u64 &uOut, keel::i64 &sOut, keel::f64 &fOut) noexcept {
                char tmp[8];
                keel::mem_copy(tmp, bufBase + byteOffsetOf(i), bsize);
                if (be && bsize > 1u) byteSwap(tmp, bsize);
                if (kind == 0) {
                    switch (bsize) {
                    case 1u: { keel::u8  x; keel::mem_copy(&x, tmp, 1u); uOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 2u: { keel::u16 x; keel::mem_copy(&x, tmp, 2u); uOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 4u: { keel::u32 x; keel::mem_copy(&x, tmp, 4u); uOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 8u: { keel::u64 x; keel::mem_copy(&x, tmp, 8u); uOut = x; fOut = keel::as<keel::f64>(x); break; }
                    }
                    sOut = keel::as<keel::i64>(uOut);
                } else if (kind == 1) {
                    switch (bsize) {
                    case 1u: { keel::i8  x; keel::mem_copy(&x, tmp, 1u); sOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 2u: { keel::i16 x; keel::mem_copy(&x, tmp, 2u); sOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 4u: { keel::i32 x; keel::mem_copy(&x, tmp, 4u); sOut = x; fOut = keel::as<keel::f64>(x); break; }
                    case 8u: { keel::i64 x; keel::mem_copy(&x, tmp, 8u); sOut = x; fOut = keel::as<keel::f64>(x); break; }
                    }
                    uOut = keel::as<keel::u64>(sOut);
                } else {
                    if (bsize == 4u) { keel::f32 x; keel::mem_copy(&x, tmp, 4u); fOut = x; }
                    else             {                     keel::mem_copy(&fOut, tmp, 8u); }
                    sOut = keel::round_sat<keel::i64>(fOut);
                    uOut = keel::round_sat<keel::u64>(fOut);
                }
            };

            switch (outType) {
            case ValueType::DOUBLE: {
                keel::f64 *dst = out.doubleDataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = d;
                }
                break;
            }
            case ValueType::SINGLE: {
                keel::f32 *dst = out.singleDataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::as<keel::f32>(d);
                }
                break;
            }
            case ValueType::CHAR: {
                char *dst = out.charDataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::as<char>(keel::round_sat<keel::u8>(d));
                }
                break;
            }
            case ValueType::UINT8: {
                keel::u8 *dst = out.uint8DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::u8>(d);
                }
                break;
            }
            case ValueType::INT8: {
                keel::i8 *dst = out.int8DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::i8>(d);
                }
                break;
            }
            case ValueType::UINT16: {
                keel::u16 *dst = out.uint16DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::u16>(d);
                }
                break;
            }
            case ValueType::INT16: {
                keel::i16 *dst = out.int16DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::i16>(d);
                }
                break;
            }
            case ValueType::UINT32: {
                keel::u32 *dst = out.uint32DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::u32>(d);
                }
                break;
            }
            case ValueType::INT32: {
                keel::i32 *dst = out.int32DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = keel::round_sat<keel::i32>(d);
                }
                break;
            }
            case ValueType::UINT64: {
                keel::u64 *dst = out.uint64DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = (kind == 0) ? u : ((kind == 1) ? (s < 0 ? keel::u64{0} : keel::as<keel::u64>(s))
                                                            : keel::round_sat<keel::u64>(d));
                }
                break;
            }
            case ValueType::INT64: {
                keel::i64 *dst = out.int64DataMut();
                for (keel::usize i = 0u; i < n; ++i) {
                    keel::u64 u = 0u; keel::i64 s = 0; keel::f64 d = 0.0;
                    readRawSample(i, u, s, d);
                    dst[i] = (kind == 1) ? s : ((kind == 0) ? (u > keel::as<keel::u64>(keel::Limits<keel::i64>::kMax)
                                                                   ? keel::Limits<keel::i64>::kMax
                                                                   : keel::as<keel::i64>(u))
                                                            : keel::round_sat<keel::i64>(d));
                }
                break;
            }
            default:
                break;
            }
        }

        const keel::usize lastOff = (skip == 0u)
                                        ? ((n - 1u) * bsize)
                                        : (((n - 1u) / blockCount) * blockStride + ((n - 1u) % blockCount) * bsize);
        f->cursor = keel::min(f->buffer.size(), f->cursor + lastOff + bsize);
    }
    if (!outs.empty())
        outs[0] = keel::move(out);
    if (outs.size() > 1u)
        outs[1] = Value::scalar(keel::as<keel::f64>(n), mr);
}

Value fwrite(const Value &fid, const Value &data, keel::ArrayRef<Value> opts,
             FsContext *fs, keel::Allocator *mr)
{
    argcheck::checkNargin(2u + opts.size(), 2u, 5u, "fwrite");
    FsContext &fsc = detail::requireMutFs(fs, "fwrite");
    if (!fid.isScalar())
        throw Error("fwrite: requires (fid, array [, precision [, machineformat]])");
    const keel::i32 id = keel::as<keel::i32>(fid.toScalar());
    auto *f = fsc.findFile(id);
    if (!f || !f->forWrite)
        throw Error("fwrite: invalid file identifier");

    keel::String precStr = keel::String::from("uint8");
    if (!opts.empty()) {
        if (!opts[0].isText())
            throw Error("fwrite: precision must be a char array");
        precStr = opts[0].toString();
    }
    const auto precOpt = parsePrecision(precStr.as_ref());
    if (!precOpt)
        throw Error(keel::format("fwrite: unsupported precision '{}'", precStr));
    const keel::i32 kind = precOpt->first;
    const keel::usize bsize = precOpt->second;

    bool be = (f->mode.find(";be") != keel::kInvalidIndex);
    if (opts.size() >= 2u) {
        if (!opts[1].isText())
            throw Error("fwrite: machine format must be a char array");
        be = parseEndian(opts[1].toString().as_ref(), "fwrite");
    }

    if (data.isObject() || data.isStruct() || data.isCell() || data.isFuncHandle())
        throw Error("fwrite: cannot write value of unsupported class",
                    0, 0, "fwrite", "", "nk:fwrite:unsupportedClass");
    const keel::usize numel = data.numel();

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    const keel::ArrayRef<keel::f64> vals = data.viewDouble(scratch);
    keel::Array<char> bytes(numel * bsize, '\0', scratch.allocator());
    char *dst = bytes.data();
    for (keel::usize i = 0u; i < numel; ++i) {
        const keel::f64 v = vals[i];
        if (kind == 0) {
            switch (bsize) {
            case 1u: { keel::u8  x = keel::as<keel::u8>(v);  keel::mem_copy(dst, &x, 1u); break; }
            case 2u: { keel::u16 x = keel::as<keel::u16>(v); keel::mem_copy(dst, &x, 2u); break; }
            case 4u: { keel::u32 x = keel::as<keel::u32>(v); keel::mem_copy(dst, &x, 4u); break; }
            case 8u: { keel::u64 x = keel::as<keel::u64>(v); keel::mem_copy(dst, &x, 8u); break; }
            }
        } else if (kind == 1) {
            switch (bsize) {
            case 1u: { keel::i8  x = keel::as<keel::i8>(v);  keel::mem_copy(dst, &x, 1u); break; }
            case 2u: { keel::i16 x = keel::as<keel::i16>(v); keel::mem_copy(dst, &x, 2u); break; }
            case 4u: { keel::i32 x = keel::as<keel::i32>(v); keel::mem_copy(dst, &x, 4u); break; }
            case 8u: { keel::i64 x = keel::as<keel::i64>(v); keel::mem_copy(dst, &x, 8u); break; }
            }
        } else {
            if (bsize == 4u) { keel::f32 x = keel::as<keel::f32>(v); keel::mem_copy(dst, &x, 4u); }
            else             {                                       keel::mem_copy(dst, &v, 8u); }
        }
        if (be && bsize > 1u)
            byteSwap(dst, bsize);
        dst += bsize;
    }

    const keel::usize writePos = f->appendOnly ? f->buffer.size() : f->cursor;
    if (writePos + bytes.size() > f->buffer.size())
        f->buffer.resize(writePos + bytes.size());
    if (!bytes.empty())
        keel::mem_copy(f->buffer.data() + writePos, bytes.data(), bytes.size());
    f->cursor = writePos + bytes.size();
    return Value::scalar(keel::as<keel::f64>(numel), mr);
}

namespace detail {

void io_fopen(const Value &filename, keel::ArrayRef<Value> opts, PluginContext *ctx,
              keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    FsContext *fsc = ctxFsMut(ctx);
    if (fsc && ctx && filename.isText()) {
        const keel::String rawPath = filename.toString();
        const keel::String mode = (!opts.empty() && opts[0].isText())
                                      ? opts[0].toString()
                                      : keel::String::from("r");
        const bool isReadOnly = !mode.empty() && mode[0] == 'r'
                                && mode.find('+') == keel::kInvalidIndex;
        if (isReadOnly && rawPath != "all") {
            auto cwdRp = fsc->resolvePath(rawPath.as_ref());
            const bool foundInCwd = cwdRp.fs
                && (cwdRp.fs->exists(cwdRp.path)
                    || (fsc->cwd().empty() && cwdRp.fs->exists(rawPath)));
            if (!foundInCwd) {
                auto rp = ctx->resolvePath(rawPath.as_ref());
                if (rp.fs && rp.fs->exists(rp.path) && rp.path != rawPath) {
                    fopen(Value::fromString(rp.path, mr), opts, fsc, outs, mr);
                    return;
                }
            }
        }
    }
    fopen(filename, opts, fsc, outs, mr);
}

Value io_fclose(const Value &fid, PluginContext *ctx, keel::Allocator *mr) { return fclose(fid, ctxFsMut(ctx), mr); }
Value io_fgetl(const Value &fid, PluginContext *ctx, keel::Allocator *mr) { return fgetl(fid, ctxFsMut(ctx), mr); }
Value io_fgets(const Value &fid, const Value &nchar, PluginContext *ctx, keel::Allocator *mr) { return fgets(fid, nchar, ctxFsMut(ctx), mr); }
Value io_feof(const Value &fid, PluginContext *ctx, keel::Allocator *mr) { return feof(fid, ctxFsMut(ctx), mr); }
void io_ferror(const Value &fid, const Value &opt, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr) { ferror(fid, opt, ctxFsMut(ctx), outs, mr); }
Value io_ftell(const Value &fid, PluginContext *ctx, keel::Allocator *mr) { return ftell(fid, ctxFsMut(ctx), mr); }
Value io_fseek(const Value &fid, const Value &offset, const Value &origin, PluginContext *ctx, keel::Allocator *mr) { return fseek(fid, offset, origin, ctxFsMut(ctx), mr); }
void io_frewind(const Value &fid, PluginContext *ctx, keel::Allocator *mr) { frewind(fid, ctxFsMut(ctx), mr); }
void io_fread(const Value &fid, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr) { fread(fid, opts, ctxFsMut(ctx), outs, mr); }
Value io_fwrite(const Value &fid, const Value &data, keel::ArrayRef<Value> opts, PluginContext *ctx, keel::Allocator *mr) { return fwrite(fid, data, opts, ctxFsMut(ctx), mr); }

} // namespace detail

} // namespace numkit::io
