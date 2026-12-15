// tests/cpp_api_test.cpp
#include <cmath>
#include <gtest/gtest.h>

#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/ref.h>
#include <keel/string.h>

#include <numkit/io.hpp>
#include <numkit/sys/lite_context.hpp>
#include <numkit/sys/vfs.hpp>
#include <numkit/value/object.hpp>
#include <numkit/value/value.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/struct_ops.hpp>

namespace {

using namespace numkit;

double matAt(const Value &v, keel::usize r, keel::usize c)
{
    return v.data<keel::f64>()[c * v.dims().rows() + r];
}

struct TempDirGuard {
    keel::String path;

    TempDirGuard()
    {
        auto td = keel::fs_create_temp_dir("nk_io_test_");
        if (td.is_ok()) {
            path = keel::move(td.value());
        } else {
            path = keel::String::from("nk_io_test_tmp");
            (void)keel::fs_create_dirs(path.as_ref());
        }
    }

    ~TempDirGuard()
    {
        if (!path.empty())
            (void)keel::fs_remove_all(path.as_ref());
    }

    keel::String join(keel::StringRef name) const
    {
        return keel::format("{}/{}", path, name);
    }
};

struct IoFixture : ::testing::Test {
    sys::LitePluginContext ctx;
    TempDirGuard tmp;

    void SetUp() override
    {
        io::install(ctx);
    }

    Value invoke1(keel::StringRef name, keel::ArrayRef<Value> args = {})
    {
        Value out;
        ctx.invoke("", name, args, 1u, keel::MutArrayRef<Value>(&out, 1u));
        return out;
    }

    void invoke0(keel::StringRef name, keel::ArrayRef<Value> args = {})
    {
        ctx.invoke("", name, args, 0u, keel::MutArrayRef<Value>{});
    }
};

TEST_F(IoFixture, InstallRegistersBuiltinsAndClasses)
{
    EXPECT_TRUE(ctx.hasFunction("io.file_io", "fopen"));
    EXPECT_TRUE(ctx.hasFunction("io.file_io", "fread"));
    EXPECT_TRUE(ctx.hasFunction("io.text", "csvread"));
    EXPECT_TRUE(ctx.hasFunction("io.text", "readmatrix"));
    EXPECT_TRUE(ctx.hasFunction("io.paths", "fullfile"));
    EXPECT_TRUE(ctx.hasFunction("io.paths", "fileparts"));
    EXPECT_FALSE(ctx.hasFunction("lang", "makeValidName"));

    EXPECT_TRUE(ctx.hasFunction("", "fopen"));
    EXPECT_TRUE(ctx.hasFunction("", "fprintf"));
    EXPECT_FALSE(ctx.hasFunction("", "sprintf"));
    EXPECT_FALSE(ctx.hasFunction("", "sscanf"));
    EXPECT_TRUE(ctx.hasFunction("", "jsonencode"));
    EXPECT_TRUE(ctx.hasFunction("", "jsondecode"));
    EXPECT_TRUE(ctx.hasFunction("", "weboptions"));
    EXPECT_TRUE(ctx.hasFunction("", "zip"));
    EXPECT_TRUE(ctx.hasFunction("", "gzip"));
    EXPECT_TRUE(ctx.hasFunction("", "save"));
    EXPECT_TRUE(ctx.hasFunction("", "load"));
    EXPECT_TRUE(ctx.hasFunction("", "readtable"));
    EXPECT_TRUE(ctx.hasFunction("", "writetable"));
    EXPECT_TRUE(ctx.hasFunction("", "xlsread"));
    EXPECT_FALSE(ctx.hasFunction("", "h5info"));
    EXPECT_FALSE(ctx.hasFunction("", "h5create"));
    EXPECT_FALSE(ctx.hasFunction("", "H5F.open"));
    EXPECT_FALSE(ctx.hasFunction("", "H5D.read"));
    EXPECT_FALSE(ctx.hasFunction("", "java.security.MessageDigest.getInstance"));
}

TEST_F(IoFixture, FileIoBinaryAndTextRoundTrip)
{
    const keel::String fpath = tmp.join("bin_io.dat");
    Value fidOut;
    {
        Value opts[1] = {Value::fromString("wb")};
        io::fopen(Value::fromString(fpath.as_ref()), opts, &ctx.fsContext(),
                  keel::MutArrayRef<Value>(&fidOut, 1u));
    }
    ASSERT_GE(fidOut.toScalar(), 3.0);

    Value payload = Value::matrix(1u, 4u, ValueType::UINT8);
    payload.dataMut<keel::u8>()[0] = 10u;
    payload.dataMut<keel::u8>()[1] = 20u;
    payload.dataMut<keel::u8>()[2] = 30u;
    payload.dataMut<keel::u8>()[3] = 40u;
    {
        Value opts[1] = {Value::fromString("uint8")};
        Value written = io::fwrite(fidOut, payload, opts, &ctx.fsContext());
        EXPECT_DOUBLE_EQ(written.toScalar(), 4.0);
    }
    EXPECT_DOUBLE_EQ(io::fclose(fidOut, &ctx.fsContext()).toScalar(), 0.0);

    Value fidIn;
    {
        Value opts[1] = {Value::fromString("rb")};
        io::fopen(Value::fromString(fpath.as_ref()), opts, &ctx.fsContext(),
                  keel::MutArrayRef<Value>(&fidIn, 1u));
    }
    ASSERT_GE(fidIn.toScalar(), 3.0);

    EXPECT_DOUBLE_EQ(io::fseek(fidIn, Value::scalar(2.0), Value::fromString("bof"), &ctx.fsContext()).toScalar(), 0.0);
    EXPECT_DOUBLE_EQ(io::ftell(fidIn, &ctx.fsContext()).toScalar(), 2.0);
    io::frewind(fidIn, &ctx.fsContext());
    EXPECT_DOUBLE_EQ(io::ftell(fidIn, &ctx.fsContext()).toScalar(), 0.0);

    Value readOuts[2];
    {
        Value opts[2] = {Value::scalar(4.0), Value::fromString("*uint8")};
        io::fread(fidIn, opts, &ctx.fsContext(), keel::MutArrayRef<Value>(readOuts, 2u));
    }
    EXPECT_DOUBLE_EQ(readOuts[1].toScalar(), 4.0);
    ASSERT_EQ(readOuts[0].type(), ValueType::UINT8);
    ASSERT_EQ(readOuts[0].numel(), 4u);
    EXPECT_EQ(readOuts[0].data<keel::u8>()[0], 10u);
    EXPECT_EQ(readOuts[0].data<keel::u8>()[3], 40u);
    EXPECT_DOUBLE_EQ(io::fclose(fidIn, &ctx.fsContext()).toScalar(), 0.0);

    // Text line reading via fgetl / fgets
    const keel::String tpath = tmp.join("lines.txt");
    Value tfid;
    {
        Value opts[1] = {Value::fromString("w")};
        io::fopen(Value::fromString(tpath.as_ref()), opts, &ctx.fsContext(),
                  keel::MutArrayRef<Value>(&tfid, 1u));
    }
    {
        Value fargs4[4] = {tfid, Value::fromString("%s\n%s\n"),
                           Value::fromString("alpha"), Value::fromString("beta")};
        Value cnt = invoke1("fprintf", fargs4);
        EXPECT_GT(cnt.toScalar(), 0.0);
    }
    EXPECT_DOUBLE_EQ(io::fclose(tfid, &ctx.fsContext()).toScalar(), 0.0);

    {
        Value opts[1] = {Value::fromString("r")};
        io::fopen(Value::fromString(tpath.as_ref()), opts, &ctx.fsContext(),
                  keel::MutArrayRef<Value>(&tfid, 1u));
    }
    Value l1 = io::fgetl(tfid, &ctx.fsContext());
    Value l2 = io::fgets(tfid, Value(), &ctx.fsContext());
    EXPECT_EQ(l1.toString(), "alpha");
    EXPECT_TRUE(l2.toString() == "beta\n" || l2.toString() == "beta\r\n");
    Value eofVal = io::fgetl(tfid, &ctx.fsContext());
    EXPECT_DOUBLE_EQ(eofVal.toScalar(), -1.0);
    EXPECT_DOUBLE_EQ(io::feof(tfid, &ctx.fsContext()).toScalar(), 1.0);
    EXPECT_DOUBLE_EQ(io::fclose(tfid, &ctx.fsContext()).toScalar(), 0.0);
}

TEST_F(IoFixture, CsvTextAndPathsApis)
{
    Value m = io::csvreadFromString("1,2,3\n4,5,6\n");
    ASSERT_EQ(m.dims().rows(), 2u);
    ASSERT_EQ(m.dims().cols(), 3u);
    EXPECT_DOUBLE_EQ(matAt(m, 0u, 0u), 1.0);
    EXPECT_DOUBLE_EQ(matAt(m, 1u, 2u), 6.0);

    Value mSkip = io::csvreadFromString("c1,c2\n10,20\n30,40\n", 1u, 0u);
    ASSERT_EQ(mSkip.dims().rows(), 2u);
    ASSERT_EQ(mSkip.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(mSkip, 0u, 0u), 10.0);

    const keel::String csvStr = io::csvwriteToString(m);
    EXPECT_NE(csvStr.as_ref().find("1,2,3"), keel::kInvalidIndex);

    Value rm = io::readmatrixFromString("100\t200\n300\t400\n");
    ASSERT_EQ(rm.dims().rows(), 2u);
    ASSERT_EQ(rm.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(rm, 1u, 0u), 300.0);

    const keel::String cpath = tmp.join("mat.csv");
    io::csvwrite(Value::fromString(cpath.as_ref()), m, {}, &ctx.fsContext());
    Value mBack = io::csvread(Value::fromString(cpath.as_ref()), {}, &ctx.fsContext());
    ASSERT_EQ(mBack.dims().rows(), 2u);
    ASSERT_EQ(mBack.dims().cols(), 3u);
    EXPECT_DOUBLE_EQ(matAt(mBack, 1u, 1u), 5.0);

    Value fpOuts[3];
    io::fileparts(keel::StringRef("/opt/data/sample.csv"), keel::MutArrayRef<Value>(fpOuts, 3u));
    EXPECT_EQ(fpOuts[0].toString(), "/opt/data");
    EXPECT_EQ(fpOuts[1].toString(), "sample");
    EXPECT_EQ(fpOuts[2].toString(), ".csv");

    const keel::StringRef parts[3] = {"alpha", "beta", "gamma.txt"};
    Value ff = io::fullfile(keel::ArrayRef<keel::StringRef>(parts, 3u));
    EXPECT_NE(ff.toString().as_ref().find("beta"), keel::kInvalidIndex);
    EXPECT_FALSE(io::tempdir(&ctx.fsContext()).toString().empty());
    EXPECT_FALSE(io::tempname(&ctx.fsContext()).toString().empty());

    // Direct C++20 FS helpers: mkdir / isfolder / isfile / dir / rmdir / pwd / cd / pathsep
    EXPECT_FALSE(io::pathsep().toString().empty());
    EXPECT_FALSE(io::pwd(&ctx.fsContext()).toString().empty());

    const keel::String sub = tmp.join("sub");
    {
        auto [st, msg, msgid] = io::mkdir<3>(Value::fromString(sub.as_ref()), Value(), &ctx.fsContext());
        EXPECT_TRUE(st.isLogical() && st.toScalar() == 1.0);
        EXPECT_TRUE(msg.toString().empty());
        EXPECT_TRUE(msgid.toString().empty());
        EXPECT_TRUE(io::isfolder(Value::fromString(sub.as_ref()), &ctx.fsContext()).toScalar() == 1.0);
        EXPECT_TRUE(io::isfile(Value::fromString(sub.as_ref()), &ctx.fsContext()).toScalar() == 0.0);

        const keel::String nestedFile = tmp.join("sub/nested.txt");
        io::writelines(Value::fromString("nested"), nestedFile.as_ref(), &ctx.fsContext());
        EXPECT_TRUE(io::isfile(Value::fromString(nestedFile.as_ref()), &ctx.fsContext()).toScalar() == 1.0);

        Value listing = io::dir(Value::fromString(sub.as_ref()), &ctx.fsContext());
        EXPECT_TRUE(structs::isArray(listing) || listing.isStruct());

        Value prevDir = io::cd(Value::fromString(sub.as_ref()), &ctx.fsContext());
        EXPECT_FALSE(prevDir.toString().empty());
        (void)io::cd(prevDir, &ctx.fsContext());

        Value recFlag[1] = {Value::fromString("s")};
        auto [rmOk, rmMsg, rmId] = io::rmdir<3>(Value::fromString(sub.as_ref()), recFlag, &ctx.fsContext());
        EXPECT_TRUE(rmOk.isLogical() && rmOk.toScalar() == 1.0);
        EXPECT_TRUE(rmMsg.toString().empty());
        EXPECT_TRUE(rmId.toString().empty());
        EXPECT_TRUE(io::isfolder(Value::fromString(sub.as_ref()), &ctx.fsContext()).toScalar() == 0.0);
    }
}

TEST_F(IoFixture, DlmWriteAndDlmReadVariants)
{
    Value m = Value::matrix(2u, 2u, ValueType::DOUBLE);
    m.dataMut<keel::f64>()[0] = 1.25;
    m.dataMut<keel::f64>()[1] = 3.5;
    m.dataMut<keel::f64>()[2] = 2.75;
    m.dataMut<keel::f64>()[3] = 4.125;

    // Positional (delim, R, C)
    const keel::String posPath = tmp.join("dlm_pos.txt");
    Value posOpts[3] = {Value::fromString(";"), Value::scalar(1.0), Value::scalar(2.0)};
    io::dlmwrite(Value::fromString(posPath.as_ref()), m, posOpts, &ctx.fsContext());
    Value posRead = io::dlmread(Value::fromString(posPath.as_ref()),
                                {Value::fromString(";"), Value::scalar(1.0), Value::scalar(2.0)},
                                &ctx.fsContext());
    ASSERT_EQ(posRead.dims().rows(), 2u);
    ASSERT_EQ(posRead.dims().cols(), 2u);
    EXPECT_NEAR(matAt(posRead, 0u, 0u), 1.25, 1e-12);
    EXPECT_NEAR(matAt(posRead, 1u, 1u), 4.125, 1e-12);

    // NV pairs + -append + precision '%.3f' + newline 'pc'
    const keel::String nvPath = tmp.join("dlm_nv.tsv");
    Value nvOpts[8] = {
        Value::fromString("delimiter"), Value::fromString("\t"),
        Value::fromString("roffset"), Value::scalar(0.0),
        Value::fromString("coffset"), Value::scalar(0.0),
        Value::fromString("precision"), Value::fromString("%.3f"),
    };
    io::dlmwrite(Value::fromString(nvPath.as_ref()), m, nvOpts, &ctx.fsContext());

    Value appendOpts[5] = {
        Value::fromString("-append"),
        Value::fromString("delimiter"), Value::fromString("\t"),
        Value::fromString("newline"), Value::fromString("unix"),
    };
    io::dlmwrite(Value::fromString(nvPath.as_ref()), m, appendOpts, &ctx.fsContext());

    Value combined = io::dlmread(Value::fromString(nvPath.as_ref()), {}, &ctx.fsContext());
    ASSERT_EQ(combined.dims().rows(), 4u);
    ASSERT_EQ(combined.dims().cols(), 2u);
    EXPECT_NEAR(matAt(combined, 0u, 1u), 2.75, 1e-3);
    EXPECT_NEAR(matAt(combined, 3u, 1u), 4.125, 1e-12);
}

TEST_F(IoFixture, JsonEncodeDecodeRoundTrip)
{
    Value vec = Value::matrix(3u, 1u, ValueType::DOUBLE);
    vec.dataMut<keel::f64>()[0] = 1.5;
    vec.dataMut<keel::f64>()[1] = std::nan("");
    vec.dataMut<keel::f64>()[2] = 3.5;

    Value st = structs::create();
    structs::fieldMut(st, "name") = Value::fromString("nk");
    structs::fieldMut(st, "flag") = Value::logicalScalar(true);
    structs::fieldMut(st, "vals") = vec;

    Value encoded = io::jsonencode(st);
    ASSERT_TRUE(encoded.isText());
    const keel::String jsonText = encoded.toString();
    EXPECT_NE(jsonText.as_ref().find("null"), keel::kInvalidIndex);
    EXPECT_NE(jsonText.as_ref().find("true"), keel::kInvalidIndex);

    Value decoded = io::jsondecode(Value::fromString(
        R"({"title":"demo","ok":true,"arr":[[1,2],[3,4]],"objs":[{"x":1},{"x":2}]})"));
    ASSERT_TRUE(decoded.isStruct());
    EXPECT_EQ(structs::field(decoded, "title").toString(), "demo");
    EXPECT_TRUE(structs::field(decoded, "ok").isLogical() && structs::field(decoded, "ok").toScalar() == 1.0);

    const Value &arr = structs::field(decoded, "arr");
    ASSERT_EQ(arr.dims().rows(), 2u);
    ASSERT_EQ(arr.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(arr, 0u, 1u), 2.0);
    EXPECT_DOUBLE_EQ(matAt(arr, 1u, 0u), 3.0);

    const Value &objs = structs::field(decoded, "objs");
    ASSERT_TRUE(structs::isArray(objs));
    ASSERT_EQ(objs.numel(), 2u);
    EXPECT_DOUBLE_EQ(structs::arrayElem(objs, 0u).get("x")->toScalar(), 1.0);
    EXPECT_DOUBLE_EQ(structs::arrayElem(objs, 1u).get("x")->toScalar(), 2.0);
}

TEST_F(IoFixture, TextscanAndTextread)
{
    const keel::String tpath = tmp.join("scan.txt");
    Value lines = cells::create(2u, 1u);
    cells::atMut(lines, 0u) = Value::fromString("x 1.5");
    cells::atMut(lines, 1u) = Value::fromString("y 2.5");
    io::writelines(lines, tpath.as_ref(), &ctx.fsContext());

    Value trArgs[2] = {Value::fromString(tpath.as_ref()), Value::fromString("%s %f")};
    Value trOuts[2];
    ctx.invoke("", "textread", trArgs, 2u, keel::MutArrayRef<Value>(trOuts, 2u));
    ASSERT_TRUE(trOuts[0].isCell());
    ASSERT_EQ(trOuts[0].numel(), 2u);
    EXPECT_EQ(cells::at(trOuts[0], 0u).toString(), "x");
    EXPECT_DOUBLE_EQ(trOuts[1].data<keel::f64>()[1], 2.5);
}

TEST_F(IoFixture, GzipAndZipRoundTrip)
{
    const keel::String srcPath = tmp.join("hello.txt");
    const keel::String outDir = tmp.join("out");
    (void)keel::fs_create_dirs(outDir.as_ref());

    Value lines = cells::create(1u, 1u);
    cells::atMut(lines, 0u) = Value::fromString("hello compression");
    io::writelines(lines, srcPath.as_ref(), &ctx.fsContext());

    Value gzList;
    io::gzip(Value::fromString(srcPath.as_ref()), Value::fromString(outDir.as_ref()),
             &ctx.fsContext(), keel::MutArrayRef<Value>(&gzList, 1u));
    ASSERT_TRUE(gzList.isCell());
    ASSERT_EQ(gzList.numel(), 1u);

    const keel::String unzDir = tmp.join("unz");
    (void)keel::fs_create_dirs(unzDir.as_ref());
    Value gunzList;
    io::gunzip(cells::at(gzList, 0u), Value::fromString(unzDir.as_ref()),
               &ctx.fsContext(), keel::MutArrayRef<Value>(&gunzList, 1u));
    ASSERT_TRUE(gunzList.isCell());
    ASSERT_EQ(gunzList.numel(), 1u);
    Value restored = io::fileread(cells::at(gunzList, 0u).toString().as_ref(), &ctx.fsContext());
    EXPECT_NE(restored.toString().as_ref().find("hello compression"), keel::kInvalidIndex);

    const keel::String zipPath = tmp.join("pack.zip");
    Value zipList;
    io::zip(Value::fromString(zipPath.as_ref()), Value::fromString(srcPath.as_ref()), Value(),
            &ctx.fsContext(), keel::MutArrayRef<Value>(&zipList, 1u));
    ASSERT_TRUE(zipList.isCell());
    ASSERT_EQ(zipList.numel(), 1u);

    const keel::String zipOut = tmp.join("zip_out");
    (void)keel::fs_create_dirs(zipOut.as_ref());
    Value unzipList;
    io::unzip(Value::fromString(zipPath.as_ref()), Value::fromString(zipOut.as_ref()),
              &ctx.fsContext(), keel::MutArrayRef<Value>(&unzipList, 1u));
    ASSERT_TRUE(unzipList.isCell());
    ASSERT_EQ(unzipList.numel(), 1u);
}

TEST_F(IoFixture, SaveAndLoadMatRoundTrip)
{
    Value a = Value::matrix(2u, 2u, ValueType::DOUBLE);
    a.dataMut<keel::f64>()[0] = 1.0;
    a.dataMut<keel::f64>()[1] = 2.0;
    a.dataMut<keel::f64>()[2] = 3.0;
    a.dataMut<keel::f64>()[3] = 4.0;

    Value vars = structs::create();
    structs::fieldMut(vars, "A") = a;
    structs::fieldMut(vars, "msg") = Value::fromString("numkit");

    const keel::String matPath = tmp.join("test_v5.mat");
    io::saveMat(vars, matPath.as_ref(), 5, false, false, &ctx.fsContext());

    Value loaded = io::loadMat(matPath.as_ref(), {}, &ctx.fsContext());
    ASSERT_TRUE(loaded.isStruct());
    const Value &aBack = structs::field(loaded, "A");
    ASSERT_EQ(aBack.dims().rows(), 2u);
    ASSERT_EQ(aBack.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(aBack, 1u, 1u), 4.0);
    EXPECT_EQ(structs::field(loaded, "msg").toString(), "numkit");
}

TEST_F(IoFixture, WebOptionsAndTableIo)
{
    Value woArgs[4] = {
        Value::fromString("Timeout"), Value::scalar(7.0),
        Value::fromString("ContentType"), Value::fromString("json")
    };
    const Value wo = io::weboptions(woArgs);
    ASSERT_TRUE(wo.isStruct());
    EXPECT_DOUBLE_EQ(structs::field(wo, "Timeout").toScalar(), 7.0);
    EXPECT_EQ(structs::field(wo, "ContentType").toString(), "json");

    const keel::String csvPath = tmp.join("tbl.csv");
    Value lines = cells::create(3u, 1u);
    cells::atMut(lines, 0u) = Value::fromString("Name,Score");
    cells::atMut(lines, 1u) = Value::fromString("Alice,95");
    cells::atMut(lines, 2u) = Value::fromString("Bob,NA");
    io::writelines(lines, csvPath.as_ref(), &ctx.fsContext());

    Value opts = io::detectImportOptions(Value::fromString(csvPath.as_ref()), {}, &ctx.fsContext());
    ASSERT_TRUE(opts.isStruct());

    Value svOpts[2] = {Value::fromString("TreatAsMissing"), Value::fromString("NA")};
    opts = io::setvaropts(opts, svOpts);

    Value rtOpts[1] = {opts};
    Value tbl = io::readtable(Value::fromString(csvPath.as_ref()), rtOpts, &ctx.fsContext());
    ASSERT_TRUE(tbl.isObject());
    EXPECT_EQ(objects::classNameRef(tbl), "table");

    const keel::String outCsv = tmp.join("tbl_out.csv");
    Value wtCsv[1] = {Value::fromString(outCsv.as_ref())};
    io::writetable(tbl, wtCsv, &ctx.fsContext());
    Value tblCsvBack = io::readtable(Value::fromString(outCsv.as_ref()), {}, &ctx.fsContext());
    ASSERT_TRUE(tblCsvBack.isObject());
    EXPECT_EQ(objects::classNameRef(tblCsvBack), "table");

    // XLSX round-trip via writetable -> readtable + xlsread
    const keel::String outXlsx = tmp.join("tbl_out.xlsx");
    Value wtXlsx[1] = {Value::fromString(outXlsx.as_ref())};
    io::writetable(tbl, wtXlsx, &ctx.fsContext());

    Value tblXlsxBack = io::readtable(Value::fromString(outXlsx.as_ref()), {}, &ctx.fsContext());
    ASSERT_TRUE(tblXlsxBack.isObject());
    EXPECT_EQ(objects::classNameRef(tblXlsxBack), "table");

    Value numOnly = io::xlsread(Value::fromString(outXlsx.as_ref()), {}, &ctx.fsContext());
    ASSERT_GE(numOnly.dims().rows(), 1u);
    EXPECT_DOUBLE_EQ(numOnly.data<keel::f64>()[0], 95.0);

    auto [xNum, xTxt, xRaw] = io::xlsread<3>(Value::fromString(outXlsx.as_ref()), {}, &ctx.fsContext());
    ASSERT_GE(xNum.dims().rows(), 1u);
    EXPECT_DOUBLE_EQ(xNum.data<keel::f64>()[0], 95.0);
    ASSERT_TRUE(xTxt.isCell());
    ASSERT_TRUE(xRaw.isCell());
    EXPECT_EQ(cells::at(xTxt, 0u).toString(), "Name");
    EXPECT_EQ(cells::at(xRaw, 0u).toString(), "Name");
}

} // namespace
