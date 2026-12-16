// src/table_io.cpp
//
// Spreadsheet (XLSX / BIFF8 XLS) and delimited text (CSV/TSV) table I/O:
// detectImportOptions, setvaropts, readtable, writetable, xlsread.

#include "io_internal.hpp"

#include <keel/algo.h>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/csv.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/number.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <keel/utf8.h>
#include <keel/xls.h>

#include <numkit/sys/fs_context.hpp>
#include <numkit/sys/vfs.hpp>
#include <numkit/value/argcheck.hpp>
#include <numkit/value/datatypes.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/object.hpp>
#include <numkit/value/table_payload.hpp>
#include <numkit/value/value_type.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/string_ops.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace {

keel::String formatTableCellLocal(const Value &col, keel::usize row)
{
    const keel::usize nr = col.dims().rows();
    const keel::usize nc = col.dims().cols();
    if (nc == 0u || row >= nr)
        return keel::String::from("[]");
    if (col.isCell()) {
        if (nc > 1u)
            return keel::format("{{1x{} cell}}", nc);
        const Value &el = cells::at(col, row);
        if (el.type() == ValueType::CHAR)
            return keel::format("'{}'", el.toString());
        if (el.type() == ValueType::STRING && el.numel() == 1u)
            return keel::format("\"{}\"", strings::elem(el, 0u));
        if (el.isScalar() && (el.isNumeric() || el.isLogical())) {
            if (el.isLogical())
                return keel::String::from(el.toBool() ? "true" : "false");
            return keel::format("{:g}", el.toScalar());
        }
        return keel::format("[{}x{} {}]", el.dims().rows(), el.dims().cols(), mtypeName(el.type()));
    }
    if (col.type() == ValueType::STRING) {
        if (nc == 1u)
            return keel::format("\"{}\"", strings::elem(col, row));
        return keel::format("{}-D string", nc);
    }
    if (col.type() == ValueType::CHAR) {
        keel::String s;
        s.reserve(nc + 2u);
        s.push_back('\'');
        const keel::ArrayRef<char> cd = col.span<char>();
        for (keel::usize j = 0u; j < nc; ++j)
            s.push_back(cd[row + j * nr]);
        s.push_back('\'');
        return s;
    }
    if (col.isLogical()) {
        if (nc == 1u)
            return keel::String::from(col.logicalSpan().data()[row] ? "true" : "false");
        keel::String os;
        for (keel::usize j = 0u; j < nc; ++j) {
            if (j > 0u) os.append("  ");
            os.append(col.logicalSpan().data()[row + j * nr] ? "true" : "false");
        }
        return os;
    }
    if (col.isNumeric()) {
        keel::ArenaTemp scratch = keel::get_scratch();
        const auto cv = coerce::viewDouble(col, scratch);
        keel::String os;
        for (keel::usize j = 0u; j < nc; ++j) {
            if (j > 0u) os.append("  ");
            keel::f64 d = cv[row + j * nr];
            if (keel::is_nan(d)) os.append("NaN");
            else if (keel::is_inf(d)) os.append(d < 0 ? "-Inf" : "Inf");
            else {
                if (d == 0.0) d = 0.0;
                keel::format_into(os, "{:g}", d);
            }
        }
        return os;
    }
    if (col.isObject())
        return keel::format("<{}>", objects::classNameRef(col));
    return keel::format("<{}>", mtypeName(col.type()));
}

bool tryParseCellDouble(keel::StringRef sr, keel::f64 &out)
{
    sr = sr.trim();
    if (sr.empty()) return false;
    const auto parsed = keel::parse_f64(sr);
    if (!parsed.is_ok()) return false;
    out = parsed.value();
    return true;
}

keel::String readRawFileBytes(const FsContext *fs, keel::StringRef filename, keel::StringRef fnName)
{
    FsContext::ResolvedPath resolved{};
    try {
        resolved = detail::effectiveFs(fs).resolvePath(filename);
    } catch (const keel::Exception &e) {
        throw Error(e.what());
    }
    if (!resolved.fs) {
        throw Error(keel::format("{}: cannot resolve '{}'", fnName, filename),
                    0, 0, fnName, "", keel::format("nk:{}:noFs", fnName));
    }
    try {
        return resolved.fs->readFileBytes(resolved.path);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("{}: {}", fnName, e.what()),
                    0, 0, fnName, "", keel::format("nk:{}:readFailed", fnName));
    }
}

keel::xls::SheetGrid parseSpreadsheetOrCsvGrid(
    keel::StringRef raw, keel::StringRef sheetName, keel::i32 sheetNum, keel::Allocator *alloc)
{
    const keel::ByteRef bytes(reinterpret_cast<const keel::u8 *>(raw.data()), raw.size());
    if (keel::xls::detect_format(bytes) != keel::xls::Format::Unknown) {
        keel::xls::SheetSelector sel{sheetName, sheetNum};
        return keel::xls::read_workbook(bytes, sel, alloc);
    }
    keel::csv::Grid cg = keel::csv::read_grid(raw, {}, alloc);
    keel::xls::SheetGrid sg(alloc);
    sg.rows = cg.rows;
    sg.cols = cg.cols;
    sg.cells.reserve(cg.rows);
    for (keel::usize r = 0u; r < cg.rows; ++r) {
        keel::Array<keel::xls::Cell> row(alloc);
        row.reserve(cg.cols);
        for (keel::usize c = 0u; c < cg.cols; ++c) {
            auto &src = cg.cells[r][c];
            row.push_back(keel::xls::Cell{src.present, src.quoted, keel::move(src.text)});
        }
        sg.cells.push_back(keel::move(row));
    }
    return sg;
}

keel::String makeUniqueVarName(const keel::Array<keel::String> &existing,
                               keel::StringRef rawName,
                               keel::usize colIdx,
                               bool preserveNames,
                               keel::Allocator *alloc)
{
    keel::String nm = keel::String::from(rawName, alloc);
    if (!preserveNames && !nm.empty())
        nm = numkit::makeValidIdentifier(nm.as_ref(), alloc);
    if (nm.empty())
        nm = keel::format_alloc(alloc, "Var{}", colIdx + 1u);
    const keel::String base = nm.clone(alloc);
    keel::i32 suffix = 1;
    auto exists = [&](keel::StringRef cand) -> bool {
        for (const auto &v : existing) {
            if (v == cand) return true;
        }
        return false;
    };
    while (exists(nm.as_ref()))
        nm = keel::format_alloc(alloc, "{}_{}", base, suffix++);
    return nm;
}

keel::String extractExportText(const Value &col, keel::usize row, keel::Allocator *alloc)
{
    if (col.type() == ValueType::STRING)
        return keel::String::from(strings::elem(col, row).as_ref(), alloc);
    if (col.isCell()) {
        const Value &el = cells::at(col, row);
        if (el.isText())
            return el.toString(alloc);
        if (el.isNumeric() && el.isScalar() && !keel::is_nan(el.toScalar()))
            return keel::format_alloc(alloc, "{:.15g}", el.toScalar());
        return keel::String(alloc);
    }
    return formatTableCellLocal(col, row).clone(alloc);
}

} // namespace

Value detectImportOptions(const Value &filename, keel::ArrayRef<Value> optsArgs,
                          FsContext *fs, keel::Allocator *mr)
{
    auto *alloc = mr ? mr : keel::default_allocator();
    if (!filename.isText()) {
        throw Error("detectImportOptions: filename must be text",
                    0, 0, "detectImportOptions", "", "nk:detectImportOptions:invalidFilename");
    }
    const keel::String fname = filename.toString();
    keel::String sheetName(alloc);
    keel::i32 sheetNum = 1;
    bool preserveNames = false;
    argcheck::ArgParser parser(optsArgs, "detectImportOptions", 2u);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (k.equals_ignore_ascii_case("Sheet")) {
            if (val.isNumeric()) sheetNum = keel::as<keel::i32>(val.toScalar());
            else sheetName = val.toString();
        } else if (k.equals_ignore_ascii_case("VariableNamingRule")) {
            preserveNames = val.toString().equals_ignore_ascii_case("preserve");
        }
    });
    const keel::String raw = readRawFileBytes(fs, fname.as_ref(), "detectImportOptions");
    const auto grid = parseSpreadsheetOrCsvGrid(raw.as_ref(), sheetName.as_ref(), sheetNum, alloc);

    keel::Array<keel::String> varNames(alloc);
    if (grid.rows > 0u) {
        for (keel::usize c = 0u; c < grid.cols; ++c) {
            varNames.push_back(makeUniqueVarName(
                varNames, grid.cells[0][c].text.as_ref(), c, preserveNames, alloc));
        }
    }
    Value vnCell = cells::create(1u, varNames.size(), mr);
    Value vtCell = cells::create(1u, varNames.size(), mr);
    for (keel::usize c = 0u; c < varNames.size(); ++c) {
        cells::atMut(vnCell, c) = Value::fromString(varNames[c], mr);
        cells::atMut(vtCell, c) = Value::fromString("double", mr);
    }
    Value vnOrigCell = cells::create(1u, grid.rows > 0u ? grid.cols : 0u, mr);
    if (grid.rows > 0u) {
        for (keel::usize c = 0u; c < grid.cols; ++c)
            cells::atMut(vnOrigCell, c) = Value::fromString(grid.cells[0][c].text, mr);
    }
    Value opts = structs::create(mr);
    structs::fieldMut(opts, "VariableNames") = vnCell;
    structs::fieldMut(opts, "OriginalVariableNames") = keel::move(vnOrigCell);
    structs::fieldMut(opts, "SelectedVariableNames") = vnCell;
    structs::fieldMut(opts, "VariableTypes") = keel::move(vtCell);
    structs::fieldMut(opts, "Sheet") = Value::fromString(sheetName, mr);
    structs::fieldMut(opts, "SheetNum") = Value::scalar(keel::as<keel::f64>(sheetNum), mr);
    structs::fieldMut(opts, "PreserveVariableNames") = Value::logicalScalar(preserveNames, mr);
    structs::fieldMut(opts, "VariableNamingRule") = Value::fromString(preserveNames ? "preserve" : "modify", mr);
    structs::fieldMut(opts, "TreatAsMissing") = cells::create(0u, 0u, mr);
    return opts;
}

Value setvaropts(const Value &optsIn, keel::ArrayRef<Value> optsArgs, keel::Allocator *mr)
{
    Value opts = optsIn;
    if (!opts.isStruct())
        return opts;
    const keel::usize kvStart = (optsArgs.size() % 2u != 0u) ? 1u : 0u;
    argcheck::ArgParser parser(optsArgs.slice(kvStart), "setvaropts", 2u + kvStart);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (k.equals_ignore_ascii_case("TreatAsMissing")) {
            auto tokens = TablePayload::extractNames(val, "setvaropts", "TreatAsMissing");
            Value c = cells::create(1u, tokens.size(), mr);
            for (keel::usize j = 0u; j < tokens.size(); ++j)
                cells::atMut(c, j) = Value::fromString(tokens[j], mr);
            structs::fieldMut(opts, "TreatAsMissing") = keel::move(c);
        }
    });
    return opts;
}

Value readtable(const Value &filename, keel::ArrayRef<Value> optsArgs,
                FsContext *fs, keel::Allocator *mr)
{
    if (!filename.isText()) {
        throw Error("readtable: first argument must be a filename",
                    0, 0, "readtable", "", "nk:readtable:invalidFilename");
    }
    auto *alloc = mr ? mr : keel::default_allocator();
    const keel::String fname = filename.toString();
    keel::String sheetName(alloc);
    keel::i32 sheetNum = 1;
    bool preserveNames = false;
    keel::i32 readVarNamesMode = -1;
    keel::Array<keel::String> treatAsMissing(alloc);
    keel::usize kvStart = 0u;

    if (!optsArgs.empty() && optsArgs[0].isStruct()) {
        const Value &opts = optsArgs[0];
        if (structs::hasField(opts, "Sheet") && !structs::field(opts, "Sheet").toString().empty())
            sheetName = structs::field(opts, "Sheet").toString();
        if (structs::hasField(opts, "SheetNum") && structs::field(opts, "SheetNum").isNumeric())
            sheetNum = keel::as<keel::i32>(structs::field(opts, "SheetNum").toScalar());
        if (structs::hasField(opts, "PreserveVariableNames") && structs::field(opts, "PreserveVariableNames").toBool())
            preserveNames = true;
        if (structs::hasField(opts, "VariableNamingRule")
            && structs::field(opts, "VariableNamingRule").toString().equals_ignore_ascii_case("preserve"))
            preserveNames = true;
        if (structs::hasField(opts, "TreatAsMissing") && !structs::field(opts, "TreatAsMissing").isEmpty())
            treatAsMissing = TablePayload::extractNames(structs::field(opts, "TreatAsMissing"), "readtable", "TreatAsMissing", alloc);
        kvStart = 1u;
    }
    argcheck::ArgParser parser(optsArgs.slice(kvStart), "readtable", 2u + kvStart);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (k.equals_ignore_ascii_case("Sheet")) {
            if (val.isNumeric()) sheetNum = keel::as<keel::i32>(val.toScalar());
            else sheetName = val.toString();
        } else if (k.equals_ignore_ascii_case("VariableNamingRule")) {
            preserveNames = val.toString().equals_ignore_ascii_case("preserve");
        } else if (k.equals_ignore_ascii_case("ReadVariableNames")) {
            readVarNamesMode = val.toBool() ? 1 : 0;
        } else if (k.equals_ignore_ascii_case("TreatAsMissing")) {
            treatAsMissing = TablePayload::extractNames(val, "readtable", "TreatAsMissing", alloc);
        }
    });
    auto isMissingToken = [&](keel::StringRef tok) -> bool {
        for (const auto &m : treatAsMissing)
            if (tok == m) return true;
        return false;
    };

    const keel::String raw = readRawFileBytes(fs, fname.as_ref(), "readtable");
    const auto grid = parseSpreadsheetOrCsvGrid(raw.as_ref(), sheetName.as_ref(), sheetNum, alloc);
    auto p = keel::make_arc_in<TablePayload>(alloc, alloc);
    if (grid.rows == 0u)
        return makeTableValue(keel::move(p), mr);

    const keel::usize maxR = grid.rows;
    const keel::usize maxC = grid.cols;
    bool hasHeader = true;
    if (readVarNamesMode == 0) {
        hasHeader = false;
    } else if (readVarNamesMode == -1) {
        keel::usize presentCount = 0u, numHeaderCount = 0u;
        for (keel::usize c = 0u; c < maxC; ++c) {
            const auto &cell = grid.cells[0][c];
            if (!cell.present || cell.text.empty()) continue;
            ++presentCount;
            keel::f64 dummy = 0.0;
            if (!cell.is_string && tryParseCellDouble(cell.text.as_ref(), dummy))
                ++numHeaderCount;
        }
        if (presentCount > 0u && numHeaderCount == presentCount)
            hasHeader = false;
    }
    const keel::usize dataStart = hasHeader ? 1u : 0u;
    const keel::usize nrows = (maxR > dataStart) ? (maxR - dataStart) : 0u;
    p->nrows = nrows;

    for (keel::usize c = 0u; c < maxC; ++c) {
        const keel::StringRef rawHeader = hasHeader ? grid.cells[0][c].text.as_ref() : keel::StringRef{};
        p->varNames.push_back(makeUniqueVarName(p->varNames, rawHeader, c, preserveNames, alloc));

        keel::usize numCount = 0u, strCount = 0u;
        for (keel::usize r = dataStart; r < maxR; ++r) {
            const auto &cell = grid.cells[r][c];
            if (!cell.present || cell.text.empty() || isMissingToken(cell.text.as_ref()))
                continue;
            keel::f64 dummy = 0.0;
            if (!cell.is_string && tryParseCellDouble(cell.text.as_ref(), dummy))
                ++numCount;
            else
                ++strCount;
        }
        const bool isNumCol = (numCount > 0u && numCount >= strCount)
                           || (numCount == 0u && strCount == 0u);
        if (isNumCol) {
            Value col = Value::matrix(nrows, 1u, ValueType::DOUBLE, mr);
            keel::f64 *dst = col.dataMut<keel::f64>();
            const keel::f64 nan = keel::Limits<keel::f64>::quiet_nan();
            for (keel::usize r = dataStart; r < maxR; ++r) {
                const auto &cell = grid.cells[r][c];
                keel::f64 d = nan;
                if (cell.present && !cell.is_string && !cell.text.empty()
                    && !isMissingToken(cell.text.as_ref())) {
                    tryParseCellDouble(cell.text.as_ref(), d);
                }
                dst[r - dataStart] = d;
            }
            p->cols.push_back(keel::move(col));
        } else {
            Value col = cells::create(nrows, 1u, mr);
            for (keel::usize r = dataStart; r < maxR; ++r)
                cells::atMut(col, r - dataStart) = Value::fromString(grid.cells[r][c].text, mr);
            p->cols.push_back(keel::move(col));
        }
    }
    return makeTableValue(keel::move(p), mr);
}

void writetable(const Value &tbl, keel::ArrayRef<Value> optsArgs,
                FsContext *fs, keel::Allocator *mr)
{
    const TablePayload *p = tablePayloadConst(tbl);
    if (!p) {
        throw Error("writetable: first argument must be a table",
                    0, 0, "writetable", "", "nk:writetable:notATable");
    }
    const keel::String filename = (!optsArgs.empty() && optsArgs[0].isText())
                                ? optsArgs[0].toString()
                                : keel::String::from("table.txt");
    const bool isXlsx = filename.size() >= 5u
                     && filename.substr(filename.size() - 5u).equals_ignore_ascii_case(".xlsx");

    keel::ArenaTemp scratch = keel::get_scratch(mr);
    keel::Allocator *sa = scratch.allocator();
    const keel::usize nc = p->width();

    keel::Array<keel::StringRef> headers(sa);
    headers.reserve(nc);
    for (keel::usize j = 0u; j < nc; ++j)
        headers.push_back(p->varNames[j].as_ref());

    keel::Array<keel::ArrayRef<keel::f64>> numCols(nc, sa);
    for (keel::usize j = 0u; j < nc; ++j) {
        if (p->cols[j].isNumeric())
            numCols[j] = coerce::viewDouble(p->cols[j], scratch);
    }

    try {
        const auto resolved = detail::effectiveFs(fs).resolvePath(filename);
        if (!resolved.fs)
            return;

        if (isXlsx) {
            keel::Array<keel::Array<keel::xls::WriteCell>> rows(sa);
            rows.reserve(p->nrows);
            for (keel::usize r = 0u; r < p->nrows; ++r) {
                keel::Array<keel::xls::WriteCell> row(sa);
                row.reserve(nc);
                for (keel::usize j = 0u; j < nc; ++j) {
                    const Value &col = p->cols[j];
                    if (col.isNumeric()) {
                        const keel::f64 d = numCols[j][r];
                        row.push_back(keel::is_finite(d)
                                          ? keel::xls::WriteCell{true, d, keel::String(sa)}
                                          : keel::xls::WriteCell{false, 0.0, keel::String(sa)});
                    } else {
                        row.push_back(keel::xls::WriteCell{false, 0.0, extractExportText(col, r, sa)});
                    }
                }
                rows.push_back(keel::move(row));
            }
            const keel::Array<keel::u8> bytes = keel::xls::write_xlsx(
                headers.as_ref(), rows.as_ref(), "Sheet1", sa);
            resolved.fs->writeFileBytes(
                resolved.path,
                keel::StringRef(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
        } else {
            keel::Array<keel::Array<keel::String>> rows(sa);
            rows.reserve(p->nrows);
            for (keel::usize r = 0u; r < p->nrows; ++r) {
                keel::Array<keel::String> row(sa);
                row.reserve(nc);
                for (keel::usize j = 0u; j < nc; ++j) {
                    const Value &col = p->cols[j];
                    if (col.isNumeric()) {
                        const keel::f64 d = numCols[j][r];
                        row.push_back(keel::is_nan(d)
                                          ? keel::String(sa)
                                          : keel::format_alloc(sa, "{:.15g}", d));
                    } else {
                        row.push_back(extractExportText(col, r, sa));
                    }
                }
                rows.push_back(keel::move(row));
            }
            const keel::String payload = keel::csv::write_grid(
                headers.as_ref(), rows.as_ref(), {}, sa);
            resolved.fs->writeFile(resolved.path, payload);
        }
    } catch (const keel::Exception &e) {
        throw Error(keel::format("writetable: {}", e.what()),
                    0, 0, "writetable", "", "nk:writetable:writeFailed");
    }
}

void xlsread(const Value &filename, keel::ArrayRef<Value> optsArgs,
             FsContext *fs, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!filename.isText()) {
        throw Error("xlsread: first argument must be a filename",
                    0, 0, "xlsread", "", "nk:xlsread:invalidFilename");
    }
    const keel::String fname = filename.toString();
    keel::String sheetName;
    keel::i32 sheetNum = 1;
    if (!optsArgs.empty()) {
        if (optsArgs[0].isNumeric() && !optsArgs[0].isEmpty())
            sheetNum = keel::as<keel::i32>(optsArgs[0].toScalar());
        else if (optsArgs[0].isText())
            sheetName = optsArgs[0].toString();
    }
    keel::ArenaTemp scratch = keel::get_scratch(mr);
    const keel::String raw = readRawFileBytes(fs, fname.as_ref(), "xlsread");
    const auto grid = parseSpreadsheetOrCsvGrid(raw.as_ref(), sheetName.as_ref(), sheetNum, scratch.allocator());
    const keel::usize maxR = grid.rows;
    const keel::usize maxC = grid.cols;

    keel::usize rMin = maxR, rMax = 0u, cMin = maxC, cMax = 0u;
    for (keel::usize r = 0u; r < maxR; ++r) {
        for (keel::usize c = 0u; c < maxC; ++c) {
            keel::f64 d = 0.0;
            const auto &cell = grid.cells[r][c];
            if (cell.present && !cell.is_string && tryParseCellDouble(cell.text.as_ref(), d)) {
                rMin = keel::min(rMin, r);
                rMax = keel::max(rMax, r + 1u);
                cMin = keel::min(cMin, c);
                cMax = keel::max(cMax, c + 1u);
            }
        }
    }
    if (!outs.empty()) {
        if (rMin < rMax && cMin < cMax) {
            const keel::usize nr = rMax - rMin, nc = cMax - cMin;
            Value num = Value::matrix(nr, nc, ValueType::DOUBLE, mr);
            keel::f64 *dst = num.dataMut<keel::f64>();
            const keel::f64 nan = keel::Limits<keel::f64>::quiet_nan();
            for (keel::usize c = 0u; c < nc; ++c) {
                for (keel::usize r = 0u; r < nr; ++r) {
                    const auto &cell = grid.cells[rMin + r][cMin + c];
                    keel::f64 d = nan;
                    if (cell.present && !cell.is_string)
                        tryParseCellDouble(cell.text.as_ref(), d);
                    dst[c * nr + r] = d;
                }
            }
            outs[0] = keel::move(num);
        } else {
            outs[0] = Value::matrix(0u, 0u, ValueType::DOUBLE, mr);
        }
    }
    if (outs.size() >= 2u) {
        Value txt = cells::create(maxR, maxC, mr);
        for (keel::usize c = 0u; c < maxC; ++c) {
            for (keel::usize r = 0u; r < maxR; ++r) {
                keel::f64 d = 0.0;
                const auto &cell = grid.cells[r][c];
                const bool isNum = cell.present && !cell.is_string
                                && tryParseCellDouble(cell.text.as_ref(), d);
                cells::atMut(txt, c * maxR + r) = Value::fromString(
                    (cell.present && !isNum) ? cell.text.as_ref() : keel::StringRef(""), mr);
            }
        }
        outs[1] = keel::move(txt);
    }
    if (outs.size() >= 3u) {
        Value rawOut = cells::create(maxR, maxC, mr);
        const keel::f64 nan = keel::Limits<keel::f64>::quiet_nan();
        for (keel::usize c = 0u; c < maxC; ++c) {
            for (keel::usize r = 0u; r < maxR; ++r) {
                const auto &cell = grid.cells[r][c];
                keel::f64 d = 0.0;
                if (!cell.present || cell.text.empty())
                    cells::atMut(rawOut, c * maxR + r) = Value::scalar(nan, mr);
                else if (!cell.is_string && tryParseCellDouble(cell.text.as_ref(), d))
                    cells::atMut(rawOut, c * maxR + r) = Value::scalar(d, mr);
                else
                    cells::atMut(rawOut, c * maxR + r) = Value::fromString(cell.text, mr);
            }
        }
        outs[2] = keel::move(rawOut);
    }
}

namespace detail {

Value io_detectImportOptions(const Value &filename, keel::ArrayRef<Value> opts,
                             PluginContext *ctx, keel::Allocator *mr)
{
    return detectImportOptions(resolveReadPathVal(ctx, filename, mr), opts, ctxFsMut(ctx), mr);
}

Value io_setvaropts(const Value &optsIn, keel::ArrayRef<Value> opts, keel::Allocator *mr)
{
    return setvaropts(optsIn, opts, mr);
}

Value io_readtable(const Value &filename, keel::ArrayRef<Value> opts,
                   PluginContext *ctx, keel::Allocator *mr)
{
    return readtable(resolveReadPathVal(ctx, filename, mr), opts, ctxFsMut(ctx), mr);
}

void io_writetable(const Value &tbl, keel::ArrayRef<Value> opts,
                   PluginContext *ctx, keel::Allocator *mr)
{
    writetable(tbl, opts, ctxFsMut(ctx), mr);
}

void io_xlsread(const Value &filename, keel::ArrayRef<Value> opts,
                PluginContext *ctx, keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    xlsread(resolveReadPathVal(ctx, filename, mr), opts, ctxFsMut(ctx), outs, mr);
}

} // namespace detail

} // namespace numkit::io
