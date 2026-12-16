// src/web.cpp
//
// HTTP/HTTPS web client builtins (weboptions, urlread, webread, websave, web)
// backed by keel::HttpClient.

#include "io_internal.hpp"

#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/exception.h>
#include <keel/format.h>
#include <keel/http.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <keel/utf8.h>

#include <numkit/value/argcheck.hpp>
#include <numkit/value/error.hpp>
#include <numkit/value/cell_ops.hpp>
#include <numkit/value/struct_ops.hpp>
#include <numkit/value/coercions.hpp>

namespace numkit::io {

namespace {

keel::String urlPercentEncode(keel::StringRef s)
{
    static constexpr const char kHex[] = "0123456789ABCDEF";
    keel::String out;
    out.reserve(s.size());
    for (keel::usize i = 0u; i < s.size(); ++i) {
        const keel::u8 c = keel::as<keel::u8>(s[i]);
        const bool unreserved = keel::is_ascii_alnum(c)
                             || c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(keel::as<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4u) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

keel::String encodeQueryPairs(const Value &cell)
{
    keel::String q;
    const keel::usize pairs = cell.numel() / 2u;
    for (keel::usize k = 0u; k < pairs; ++k) {
        if (!q.empty()) q.push_back('&');
        q.append(urlPercentEncode(cells::at(cell, 2u * k).toString().as_ref()).as_ref());
        q.push_back('=');
        q.append(urlPercentEncode(cells::at(cell, 2u * k + 1u).toString().as_ref()).as_ref());
    }
    return q;
}

void applyTimeoutSec(const Value &tv, keel::http::HttpRequest &req)
{
    if (!tv.isNumeric() || tv.isEmpty()) return;
    keel::f64 sec = 0.0;
    if (tv.isScalar() && !tv.isComplex()) {
        sec = tv.toScalar();
    } else {
        keel::ArenaTemp scratch = keel::get_scratch();
        sec = coerce::viewDouble(tv, scratch)[0];
    }
    if (keel::is_finite(sec) && sec > 0.0) {
        const keel::f64 msF = sec * 1000.0;
        const keel::f64 maxU32 = keel::as<keel::f64>(keel::Limits<keel::u32>::kMax);
        const keel::u32 ms = (msF >= maxU32) ? keel::Limits<keel::u32>::kMax : keel::as<keel::u32>(msF);
        req.connect_timeout_ms = ms;
        req.read_timeout_ms = ms;
    }
}

void applyWebOptions(const Value &opts, keel::http::HttpRequest &req, keel::String &contentTypeOut)
{
    if (!opts.isStruct()) return;
    if (structs::hasField(opts, "Timeout")) {
        applyTimeoutSec(structs::field(opts, "Timeout"), req);
    }
    if (structs::hasField(opts, "UserAgent") && structs::field(opts, "UserAgent").isText()) {
        req.user_agent = structs::field(opts, "UserAgent").toString();
    }
    if (structs::hasField(opts, "ContentType") && structs::field(opts, "ContentType").isText()) {
        contentTypeOut = structs::field(opts, "ContentType").toString();
        contentTypeOut.to_ascii_lower_in_place();
    }
    if (structs::hasField(opts, "RequestMethod") && structs::field(opts, "RequestMethod").isText()) {
        keel::String m = structs::field(opts, "RequestMethod").toString();
        m.to_ascii_lower_in_place();
        if (m == "post") req.method = keel::http::HttpMethod::Post;
        else if (m == "put") req.method = keel::http::HttpMethod::Put;
        else if (m == "delete") req.method = keel::http::HttpMethod::Delete;
        else if (m == "patch") req.method = keel::http::HttpMethod::Patch;
        else req.method = keel::http::HttpMethod::Get;
    }
    if (structs::hasField(opts, "HeaderFields") && structs::field(opts, "HeaderFields").isCell()) {
        const Value &hf = structs::field(opts, "HeaderFields");
        const keel::usize rows = hf.dims().rows();
        const keel::usize cols = hf.dims().cols();
        if (cols == 2u) {
            for (keel::usize r = 0u; r < rows; ++r) {
                keel::http::HttpHeader hdr;
                hdr.name = cells::at(hf, r).toString();
                hdr.value = cells::at(hf, rows + r).toString();
                req.headers.push_back(keel::move(hdr));
            }
        }
    }
}

} // namespace

Value weboptions(keel::ArrayRef<Value> optsArgs, keel::Allocator *mr)
{
    Value opts = structs::create(mr);
    structs::fieldMut(opts, "CharacterEncoding") = Value::fromString("auto", mr);
    structs::fieldMut(opts, "UserAgent") = Value::fromString("NumKit/1.0", mr);
    structs::fieldMut(opts, "Timeout") = Value::scalar(15.0, mr);
    structs::fieldMut(opts, "Username") = Value::fromString("", mr);
    structs::fieldMut(opts, "Password") = Value::fromString("", mr);
    structs::fieldMut(opts, "KeyName") = Value::fromString("", mr);
    structs::fieldMut(opts, "KeyValue") = Value::fromString("", mr);
    structs::fieldMut(opts, "ContentType") = Value::fromString("auto", mr);
    structs::fieldMut(opts, "MediaType") = Value::fromString("auto", mr);
    structs::fieldMut(opts, "RequestMethod") = Value::fromString("auto", mr);
    structs::fieldMut(opts, "ArrayFormat") = Value::fromString("csv", mr);
    structs::fieldMut(opts, "HeaderFields") = cells::create(0u, 0u, mr);
    structs::fieldMut(opts, "CertificateFilename") = Value::fromString("default", mr);
    argcheck::ArgParser parser(optsArgs, "weboptions", 1u);
    parser.forEachRawNvPair(
        [&](keel::StringRef k, const Value &val) {
            structs::fieldMut(opts, k) = val;
        },
        "nk:weboptions:badParamName");
    return opts;
}

void urlread(const Value &url, keel::ArrayRef<Value> opts,
             keel::MutArrayRef<Value> outs, keel::Allocator *mr)
{
    if (!url.isText())
        throw Error("urlread: URL must be a character vector or string",
                    0, 0, "urlread", "", "nk:urlread:invalidUrl");
    keel::http::HttpRequest req;
    req.url = url.toString();
    req.connect_timeout_ms = 10000u;
    req.read_timeout_ms = 30000u;

    keel::usize i = 0u;
    if (i + 1u < opts.size() && opts[i].isText()) {
        keel::String m = opts[i].toString();
        m.to_ascii_lower_in_place();
        if (m == "get" && opts[i + 1u].isCell()) {
            const keel::String q = encodeQueryPairs(opts[i + 1u]);
            if (!q.empty()) {
                req.url.push_back(req.url.find('?') == keel::kInvalidIndex ? '?' : '&');
                req.url.append(q.as_ref());
            }
            i = 2u;
        } else if (m == "post" && opts[i + 1u].isCell()) {
            req.method = keel::http::HttpMethod::Post;
            const keel::String q = encodeQueryPairs(opts[i + 1u]);
            req.body.resize(q.size());
            if (!q.empty())
                keel::mem_copy(req.body.data(), q.data(), q.size());
            keel::http::HttpHeader ct;
            ct.name = keel::String::from("Content-Type");
            ct.value = keel::String::from("application/x-www-form-urlencoded");
            req.headers.push_back(keel::move(ct));
            i = 2u;
        }
    }
    argcheck::ArgParser parser(opts.slice(i), "urlread", 2u + i);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (k.equals_ignore_ascii_case("timeout")) {
            applyTimeoutSec(val, req);
        } else if (k.equals_ignore_ascii_case("useragent") && val.isText()) {
            req.user_agent = val.toString();
        }
    });

    keel::http::HttpClient client("NumKit/1.0");
    auto res = client.execute(req);
    if (res.is_err() || !res->is_success()) {
        if (outs.size() >= 2u) {
            outs[0] = Value::fromString("", mr);
            outs[1] = Value::scalar(0.0, mr);
            return;
        }
        const keel::String msg = res.is_err()
            ? keel::format("urlread: {} for '{}'",
                           res.error().message.empty()
                               ? keel::error_message(res.error().code)
                               : keel::StringRef(res.error().message),
                           req.url)
            : keel::format("urlread: HTTP status {} for '{}'", res->status_code, req.url);
        throw Error(msg, 0, 0, "urlread", "", "nk:urlread:requestFailed");
    }
    const keel::http::HttpResponse &resp = res.value();
    if (!outs.empty())
        outs[0] = Value::fromString(resp.body_as_text(), mr);
    if (outs.size() >= 2u)
        outs[1] = Value::scalar(1.0, mr);
}

Value webread(const Value &url, keel::ArrayRef<Value> opts, keel::Allocator *mr)
{
    if (!url.isText())
        throw Error("webread: URL must be a character vector or string",
                    0, 0, "webread", "", "nk:webread:invalidUrl");
    keel::http::HttpRequest req;
    req.url = url.toString();
    req.connect_timeout_ms = 10000u;
    req.read_timeout_ms = 30000u;
    keel::String contentType = keel::String::from("auto");

    keel::usize end = opts.size();
    if (end >= 1u && opts[end - 1u].isStruct()) {
        applyWebOptions(opts[end - 1u], req, contentType);
        --end;
    }
    keel::String q;
    argcheck::ArgParser parser(opts.slice(0u, end), "webread", 2u);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (!q.empty()) q.push_back('&');
        q.append(urlPercentEncode(k).as_ref());
        q.push_back('=');
        q.append(urlPercentEncode(val.toString().as_ref()).as_ref());
    });
    if (!q.empty()) {
        req.url.push_back(req.url.find('?') == keel::kInvalidIndex ? '?' : '&');
        req.url.append(q.as_ref());
    }

    keel::http::HttpClient client("NumKit/1.0");
    auto res = client.execute(req);
    if (res.is_err() || !res->is_success()) {
        const keel::String msg = res.is_err()
            ? keel::format("webread: {} for '{}'",
                           res.error().message.empty()
                               ? keel::error_message(res.error().code)
                               : keel::StringRef(res.error().message),
                           req.url)
            : keel::format("webread: HTTP status {} for '{}'", res->status_code, req.url);
        throw Error(msg, 0, 0, "webread", "", "nk:webread:requestFailed");
    }
    const keel::http::HttpResponse &resp = res.value();

    keel::String ctLower = resp.content_type.clone();
    ctLower.to_ascii_lower_in_place();
    const bool isJson = (contentType == "json")
                     || (contentType == "auto" && ctLower.find("json") != keel::kInvalidIndex);
    if (isJson) {
        return jsondecode(Value::fromString(resp.body_as_text(), mr), {}, mr);
    }
    if (contentType == "binary") {
        Value arr = Value::matrix(resp.body.size(), 1u, ValueType::UINT8, mr);
        keel::u8 *dst = arr.dataMut<keel::u8>();
        if (!resp.body.empty()) keel::mem_copy(dst, resp.body.data(), resp.body.size());
        return arr;
    }
    return Value::fromString(resp.body_as_text(), mr);
}

Value websave(const Value &filename, const Value &url, keel::ArrayRef<Value> opts,
              FsContext *fs, keel::Allocator *mr)
{
    if (!filename.isText())
        throw Error("websave: filename must be a character vector or string",
                    0, 0, "websave", "", "nk:websave:invalidFilename");
    if (!url.isText())
        throw Error("websave: URL must be a character vector or string",
                    0, 0, "websave", "", "nk:websave:invalidUrl");
    const keel::String fname = filename.toString();
    keel::http::HttpRequest req;
    req.url = url.toString();
    req.connect_timeout_ms = 10000u;
    req.read_timeout_ms = 30000u;
    req.max_response_bytes = 64u * 1024u * 1024u;
    keel::String contentType = keel::String::from("auto");

    keel::usize end = opts.size();
    if (end >= 1u && opts[end - 1u].isStruct()) {
        applyWebOptions(opts[end - 1u], req, contentType);
        --end;
    }
    keel::String q;
    argcheck::ArgParser parser(opts.slice(0u, end), "websave", 3u);
    parser.forEachRawNvPair([&](keel::StringRef k, const Value &val) {
        if (!q.empty()) q.push_back('&');
        q.append(urlPercentEncode(k).as_ref());
        q.push_back('=');
        q.append(urlPercentEncode(val.toString().as_ref()).as_ref());
    });
    if (!q.empty()) {
        req.url.push_back(req.url.find('?') == keel::kInvalidIndex ? '?' : '&');
        req.url.append(q.as_ref());
    }

    keel::http::HttpClient client("NumKit/1.0");
    auto res = client.execute(req);
    if (res.is_err() || !res->is_success()) {
        const keel::String msg = res.is_err()
            ? keel::format("websave: {} for '{}'",
                           res.error().message.empty()
                               ? keel::error_message(res.error().code)
                               : keel::StringRef(res.error().message),
                           req.url)
            : keel::format("websave: HTTP status {} for '{}'", res->status_code, req.url);
        throw Error(msg, 0, 0, "websave", "", "nk:websave:requestFailed");
    }
    const keel::http::HttpResponse &resp = res.value();

    const FsContext &fsc = detail::effectiveFs(fs);
    const FsContext::ResolvedPath resolved = fsc.resolvePath(fname.as_ref());
    if (!resolved.fs)
        throw Error("websave: cannot resolve output path",
                    0, 0, "websave", "", "nk:websave:writeFailed");
    const keel::StringRef payload = keel::StringRef(reinterpret_cast<const char *>(resp.body.data()), resp.body.size());
    try {
        resolved.fs->writeFile(resolved.path, payload);
    } catch (const keel::Exception &e) {
        throw Error(keel::format("websave: failed to write '{}': {}", fname, e.what()),
                    0, 0, "websave", "", "nk:websave:writeFailed");
    }
    return Value::fromString(resolved.path, mr);
}

namespace detail {

Value io_weboptions(keel::ArrayRef<Value> opts, keel::Allocator *mr) { return weboptions(opts, mr); }

Value io_websave(const Value &filename, const Value &url, keel::ArrayRef<Value> opts,
                 PluginContext *ctx, keel::Allocator *mr)
{
    return websave(filename, url, opts, ctxFsMut(ctx), mr);
}

Value io_web(const Value &url, PluginContext *ctx, keel::Allocator *mr)
{
    if (!url.isUnset() && !url.isText())
        throw Error("web: requires a string URL", 0, 0, "web", "", "nk:web:nargin");
    if (ctx) {
        if (!url.isUnset()) {
            ctx->outputText(keel::format("Warning: web: no browser in the nk CLI — URL '{}' not opened.\n",
                                         url.toString()));
        } else {
            ctx->outputText("Warning: web: no browser in the nk CLI.\n");
        }
    }
    return Value::scalar(0.0, mr);
}

} // namespace detail

} // namespace numkit::io
