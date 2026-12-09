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

namespace {

using namespace numkit;

double matAt(const Value &v, keel::usize r, keel::usize c)
{
    return v.doubleData()[c * v.dims().rows() + r];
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
    EXPECT_TRUE(ctx.hasFunction("lang", "makeValidName"));

    EXPECT_TRUE(ctx.hasFunction("", "fopen"));
    EXPECT_TRUE(ctx.hasFunction("", "fprintf"));
    EXPECT_TRUE(ctx.hasFunction("", "sprintf"));
    EXPECT_TRUE(ctx.hasFunction("", "sscanf"));
    EXPECT_TRUE(ctx.hasFunction("", "jsonencode"));
    EXPECT_TRUE(ctx.hasFunction("", "jsondecode"));
    EXPECT_TRUE(ctx.hasFunction("", "weboptions"));
    EXPECT_TRUE(ctx.hasFunction("", "zip"));
    EXPECT_TRUE(ctx.hasFunction("", "gzip"));
    EXPECT_TRUE(ctx.hasFunction("", "save"));
    EXPECT_TRUE(ctx.hasFunction("", "load"));
    EXPECT_TRUE(ctx.hasFunction("", "readtable"));
    EXPECT_TRUE(ctx.hasFunction("", "xlsread"));
    EXPECT_TRUE(ctx.hasFunction("", "h5info"));
    EXPECT_TRUE(ctx.hasFunction("", "h5create"));
    EXPECT_TRUE(ctx.hasFunction("", "H5F.open"));
    EXPECT_TRUE(ctx.hasFunction("", "H5D.read"));
    EXPECT_TRUE(ctx.hasFunction("", "java.security.MessageDigest.getInstance"));

    EXPECT_NE(ctx.findClass("java.security.MessageDigest"), nullptr);
    EXPECT_NE(ctx.findClass("H5ML.id"), nullptr);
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
    payload.uint8DataMut()[0] = 10u;
    payload.uint8DataMut()[1] = 20u;
    payload.uint8DataMut()[2] = 30u;
    payload.uint8DataMut()[3] = 40u;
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
    EXPECT_EQ(readOuts[0].uint8Data()[0], 10u);
    EXPECT_EQ(readOuts[0].uint8Data()[3], 40u);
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

    // mkdir / isfolder / dir / rmdir via plugin entries
    const keel::String sub = tmp.join("sub");
    {
        Value args[1] = {Value::fromString(sub.as_ref())};
        Value ok = invoke1("mkdir", args);
        EXPECT_TRUE(ok.isLogical() && ok.toScalar() == 1.0);
        EXPECT_TRUE(invoke1("isfolder", args).toScalar() == 1.0);
        EXPECT_TRUE(invoke1("isfile", args).toScalar() == 0.0);
        Value okRm = invoke1("rmdir", args);
        EXPECT_TRUE(okRm.isLogical() && okRm.toScalar() == 1.0);
    }
}

TEST_F(IoFixture, JsonEncodeDecodeRoundTrip)
{
    Value vec = Value::matrix(3u, 1u, ValueType::DOUBLE);
    vec.doubleDataMut()[0] = 1.5;
    vec.doubleDataMut()[1] = std::nan("");
    vec.doubleDataMut()[2] = 3.5;

    Value st = Value::structure();
    st.field("name") = Value::fromString("nk");
    st.field("flag") = Value::logicalScalar(true);
    st.field("vals") = vec;

    Value encoded = io::jsonencode(st);
    ASSERT_TRUE(encoded.isText());
    const keel::String jsonText = encoded.toString();
    EXPECT_NE(jsonText.as_ref().find("null"), keel::kInvalidIndex);
    EXPECT_NE(jsonText.as_ref().find("true"), keel::kInvalidIndex);

    Value decoded = io::jsondecode(Value::fromString(
        R"({"title":"demo","ok":true,"arr":[[1,2],[3,4]],"objs":[{"x":1},{"x":2}]})"));
    ASSERT_TRUE(decoded.isStruct());
    EXPECT_EQ(decoded.field("title").toString(), "demo");
    EXPECT_TRUE(decoded.field("ok").isLogical() && decoded.field("ok").toScalar() == 1.0);

    const Value &arr = decoded.field("arr");
    ASSERT_EQ(arr.dims().rows(), 2u);
    ASSERT_EQ(arr.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(arr, 0u, 1u), 2.0);
    EXPECT_DOUBLE_EQ(matAt(arr, 1u, 0u), 3.0);

    const Value &objs = decoded.field("objs");
    ASSERT_TRUE(objs.isStructArray());
    ASSERT_EQ(objs.numel(), 2u);
    EXPECT_DOUBLE_EQ(objs.structArrayElem(0u).get("x")->toScalar(), 1.0);
    EXPECT_DOUBLE_EQ(objs.structArrayElem(1u).get("x")->toScalar(), 2.0);
}

TEST_F(IoFixture, PrintScanAndSscanf)
{
    Value spArgs[3] = {Value::fromString("%d-%s"), Value::scalar(42.0), Value::fromString("ok")};
    Value sp = invoke1("sprintf", spArgs);
    EXPECT_EQ(sp.toString(), "42-ok");

    Value ssArgs[2] = {Value::fromString("10 20 30"), Value::fromString("%f")};
    Value ssOuts[2];
    ctx.invoke("", "sscanf", ssArgs, 2u, keel::MutArrayRef<Value>(ssOuts, 2u));
    ASSERT_EQ(ssOuts[0].numel(), 3u);
    EXPECT_DOUBLE_EQ(ssOuts[0].doubleData()[0], 10.0);
    EXPECT_DOUBLE_EQ(ssOuts[0].doubleData()[2], 30.0);
    EXPECT_DOUBLE_EQ(ssOuts[1].toScalar(), 3.0);

    const keel::String tpath = tmp.join("scan.txt");
    Value lines = Value::cell(2u, 1u);
    lines.cellAt(0u) = Value::fromString("x 1.5");
    lines.cellAt(1u) = Value::fromString("y 2.5");
    io::writelines(lines, tpath.as_ref(), &ctx.fsContext());

    Value trArgs[2] = {Value::fromString(tpath.as_ref()), Value::fromString("%s %f")};
    Value trOuts[2];
    ctx.invoke("", "textread", trArgs, 2u, keel::MutArrayRef<Value>(trOuts, 2u));
    ASSERT_TRUE(trOuts[0].isCell());
    ASSERT_EQ(trOuts[0].numel(), 2u);
    EXPECT_EQ(trOuts[0].cellAt(0u).toString(), "x");
    EXPECT_DOUBLE_EQ(trOuts[1].doubleData()[1], 2.5);
}

TEST_F(IoFixture, GzipAndZipRoundTrip)
{
    const keel::String srcPath = tmp.join("hello.txt");
    const keel::String outDir = tmp.join("out");
    (void)keel::fs_create_dirs(outDir.as_ref());

    Value lines = Value::cell(1u, 1u);
    lines.cellAt(0u) = Value::fromString("hello compression");
    io::writelines(lines, srcPath.as_ref(), &ctx.fsContext());

    Value gzList;
    io::gzip(Value::fromString(srcPath.as_ref()), Value::fromString(outDir.as_ref()),
             &ctx.fsContext(), keel::MutArrayRef<Value>(&gzList, 1u));
    ASSERT_TRUE(gzList.isCell());
    ASSERT_EQ(gzList.numel(), 1u);

    const keel::String unzDir = tmp.join("unz");
    (void)keel::fs_create_dirs(unzDir.as_ref());
    Value gunzList;
    io::gunzip(gzList.cellAt(0u), Value::fromString(unzDir.as_ref()),
               &ctx.fsContext(), keel::MutArrayRef<Value>(&gunzList, 1u));
    ASSERT_TRUE(gunzList.isCell());
    ASSERT_EQ(gunzList.numel(), 1u);
    Value restored = io::fileread(gunzList.cellAt(0u).toString().as_ref(), &ctx.fsContext());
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

TEST_F(IoFixture, JavaSecurityMessageDigestSha256)
{
    Value algoArgs[1] = {Value::fromString("SHA-256")};
    Value md = invoke1("java.security.MessageDigest.getInstance", algoArgs);
    ASSERT_TRUE(md.isObject());

    Value msg = Value::matrix(1u, 3u, ValueType::UINT8);
    msg.uint8DataMut()[0] = 'a';
    msg.uint8DataMut()[1] = 'b';
    msg.uint8DataMut()[2] = 'c';
    Value updArgs[2] = {md, msg};
    invoke0("update", updArgs);

    Value digArgs[1] = {md};
    Value digest = invoke1("digest", digArgs);
    ASSERT_EQ(digest.type(), ValueType::INT8);
    ASSERT_EQ(digest.numel(), 32u);
    EXPECT_EQ(static_cast<unsigned char>(digest.int8Data()[0]), 0xba);
    EXPECT_EQ(static_cast<unsigned char>(digest.int8Data()[1]), 0x78);
    EXPECT_EQ(static_cast<unsigned char>(digest.int8Data()[2]), 0x16);
    EXPECT_EQ(static_cast<unsigned char>(digest.int8Data()[3]), 0xbf);
}

TEST_F(IoFixture, SaveAndLoadMatRoundTrip)
{
    Value a = Value::matrix(2u, 2u, ValueType::DOUBLE);
    a.doubleDataMut()[0] = 1.0;
    a.doubleDataMut()[1] = 2.0;
    a.doubleDataMut()[2] = 3.0;
    a.doubleDataMut()[3] = 4.0;

    Value vars = Value::structure();
    vars.field("A") = a;
    vars.field("msg") = Value::fromString("numkit");

    const keel::String matPath = tmp.join("test_v5.mat");
    io::saveMat(vars, matPath.as_ref(), 5, false, false, &ctx.fsContext());

    Value loaded = io::loadMat(matPath.as_ref(), {}, &ctx.fsContext());
    ASSERT_TRUE(loaded.isStruct());
    const Value &aBack = loaded.field("A");
    ASSERT_EQ(aBack.dims().rows(), 2u);
    ASSERT_EQ(aBack.dims().cols(), 2u);
    EXPECT_DOUBLE_EQ(matAt(aBack, 1u, 1u), 4.0);
    EXPECT_EQ(loaded.field("msg").toString(), "numkit");
}

TEST_F(IoFixture, WebOptionsAndTableIo)
{
    Value woArgs[4] = {
        Value::fromString("Timeout"), Value::scalar(7.0),
        Value::fromString("ContentType"), Value::fromString("json")
    };
    Value wo = io::weboptions(woArgs);
    ASSERT_TRUE(wo.isStruct());
    EXPECT_DOUBLE_EQ(wo.field("Timeout").toScalar(), 7.0);
    EXPECT_EQ(wo.field("ContentType").toString(), "json");

    Value mvArgs[1] = {Value::fromString("1st col!")};
    Value valid = invoke1("makeValidName", mvArgs);
    EXPECT_EQ(valid.toString(), "x1st_col_");

    const keel::String csvPath = tmp.join("tbl.csv");
    Value lines = Value::cell(3u, 1u);
    lines.cellAt(0u) = Value::fromString("Name,Score");
    lines.cellAt(1u) = Value::fromString("Alice,95");
    lines.cellAt(2u) = Value::fromString("Bob,NA");
    io::writelines(lines, csvPath.as_ref(), &ctx.fsContext());

    Value detArgs[1] = {Value::fromString(csvPath.as_ref())};
    Value opts = invoke1("detectImportOptions", detArgs);
    ASSERT_TRUE(opts.isStruct());

    Value svArgs[3] = {opts, Value::fromString("TreatAsMissing"), Value::fromString("NA")};
    opts = invoke1("setvaropts", svArgs);

    Value rtArgs[2] = {Value::fromString(csvPath.as_ref()), opts};
    Value tbl = invoke1("readtable", rtArgs);
    ASSERT_TRUE(tbl.isObject());
    EXPECT_EQ(tbl.objectClassNameRef(), "table");

    const keel::String outCsv = tmp.join("tbl_out.csv");
    Value wtArgs[2] = {tbl, Value::fromString(outCsv.as_ref())};
    invoke0("writetable", wtArgs);
    Value backText = io::fileread(outCsv.as_ref(), &ctx.fsContext());
    EXPECT_NE(backText.toString().as_ref().find("Alice"), keel::kInvalidIndex);
}

TEST_F(IoFixture, Hdf5HighAndLowLevelRoundTrip)
{
    const keel::String h5Path = tmp.join("data.h5");
    Value sz = Value::matrix(1u, 2u, ValueType::DOUBLE);
    sz.doubleDataMut()[0] = 2.0;
    sz.doubleDataMut()[1] = 3.0;

    {
        Value args[3] = {Value::fromString(h5Path.as_ref()), Value::fromString("/ds"), sz};
        invoke0("h5create", args);
    }

    Value data = Value::matrix(2u, 3u, ValueType::DOUBLE);
    for (keel::usize i = 0u; i < 6u; ++i)
        data.doubleDataMut()[i] = keel::as<keel::f64>(i + 1u);

    {
        Value args[3] = {Value::fromString(h5Path.as_ref()), Value::fromString("/ds"), data};
        invoke0("h5write", args);
    }

    {
        Value args[4] = {Value::fromString(h5Path.as_ref()), Value::fromString("/ds"),
                         Value::fromString("unit"), Value::fromString("m/s")};
        invoke0("h5writeatt", args);
    }

    {
        Value args[2] = {Value::fromString(h5Path.as_ref()), Value::fromString("/ds")};
        Value back = invoke1("h5read", args);
        ASSERT_EQ(back.dims().rows(), 2u);
        ASSERT_EQ(back.dims().cols(), 3u);
        EXPECT_DOUBLE_EQ(back.doubleData()[0], 1.0);
        EXPECT_DOUBLE_EQ(back.doubleData()[5], 6.0);
    }

    {
        Value args[3] = {Value::fromString(h5Path.as_ref()), Value::fromString("/ds"),
                         Value::fromString("unit")};
        Value att = invoke1("h5readatt", args);
        EXPECT_EQ(att.toString(), "m/s");
    }

    {
        Value args[1] = {Value::fromString(h5Path.as_ref())};
        Value info = invoke1("h5info", args);
        ASSERT_TRUE(info.isStruct());
        EXPECT_TRUE(info.field("Datasets").isStructArray() || info.field("Datasets").isStruct());
    }

    // Low-level H5F / H5D / H5S
    Value fid;
    {
        Value args[3] = {Value::fromString(h5Path.as_ref()), Value::fromString("H5F_ACC_RDONLY"),
                         Value::fromString("H5P_DEFAULT")};
        fid = invoke1("H5F.open", args);
        ASSERT_TRUE(fid.isObject());
    }
    Value did;
    {
        Value args[2] = {fid, Value::fromString("/ds")};
        did = invoke1("H5D.open", args);
        ASSERT_TRUE(did.isObject());
    }
    {
        Value args[1] = {did};
        Value readBack = invoke1("H5D.read", args);
        ASSERT_EQ(readBack.numel(), 6u);
        EXPECT_DOUBLE_EQ(readBack.doubleData()[2], 3.0);
        invoke0("H5D.close", args);
    }
    {
        Value args[1] = {fid};
        invoke0("H5F.close", args);
    }
}

} // namespace
