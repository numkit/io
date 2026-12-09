// src/hdf5_low_fg.cpp
//
// Low-level HDF5 packages (`H5F` file operations and `H5G` group operations).

#include "hdf5_low_handles.hpp"

namespace numkit::io::hdf5_low {

namespace {

void h5f_create(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 4u, "H5F.create");
    auto *mr = ctx.engine->allocator();
    const keel::String path = requireScalarText(args[0], "H5F.create", "filename");

    keel::hdf5::CreateMode mode = keel::hdf5::CreateMode::Truncate;
    if (args.size() >= 2u) {
        const keel::i64 flags = resolveConstOrInt(args[1], "H5F.create");
        if (flags == 4) mode = keel::hdf5::CreateMode::Exclusive;
        else if (flags == 2) mode = keel::hdf5::CreateMode::Truncate;
        else throwH5Error("H5F.create", "invalid creation flags (expected H5F_ACC_TRUNC or H5F_ACC_EXCL)");
    }

    keel::hdf5::FileCreateProps fcpl{};
    keel::hdf5::FileAccessProps fapl{};
    if (args.size() >= 3u) {
        if (const auto *p = resolveOptionalPlist(args[2], PListKind::FileCreate, "H5F.create")) fcpl = p->fcpl;
    }
    if (args.size() >= 4u) {
        if (const auto *p = resolveOptionalPlist(args[3], PListKind::FileAccess, "H5F.create")) fapl = p->fapl;
    }

    auto box = keel::make_arc_in<SharedFileBox>(mr, mr);
    box->file = createNewHdf5(ctx.engine, path.as_ref(), mode, fcpl, fapl, "H5F.create", mr);
    box->path = path.clone(mr);
    box->writable = true;

    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::File;
    hp->fileBox = keel::move(box);
    hp->objPath = keel::String::from("/", mr);
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5f_open(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 3u, "H5F.open");
    auto *mr = ctx.engine->allocator();
    const keel::String path = requireScalarText(args[0], "H5F.open", "filename");

    bool rdwr = false;
    if (args.size() >= 2u) {
        const keel::i64 flags = resolveConstOrInt(args[1], "H5F.open");
        if ((flags & 1) != 0) rdwr = true;
        else if ((flags & ~64) == 0) rdwr = false;
        else throwH5Error("H5F.open", "invalid open flags (expected H5F_ACC_RDONLY or H5F_ACC_RDWR)");
    }

    keel::hdf5::FileAccessProps fapl{};
    if (args.size() >= 3u) {
        if (const auto *p = resolveOptionalPlist(args[2], PListKind::FileAccess, "H5F.open")) fapl = p->fapl;
    }

    auto box = keel::make_arc_in<SharedFileBox>(mr, mr);
    keel::String resolvedPath(mr);
    if (rdwr) {
        box->file = openHdf5ReadWrite(ctx.engine, path.as_ref(), "H5F.open", fapl, mr);
        box->path = path.clone(mr);
        box->writable = true;
    } else {
        box->file = openHdf5Read(ctx.engine, path.as_ref(), "H5F.open", &resolvedPath, fapl, mr);
        box->path = resolvedPath.empty() ? path.clone(mr) : keel::move(resolvedPath);
        box->writable = false;
    }

    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::File;
    hp->fileBox = keel::move(box);
    hp->objPath = keel::String::from("/", mr);
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5f_reopen(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.reopen");
    auto *mr = ctx.engine->allocator();
    H5IdPayload &orig = requireValidH5Id(args[0], "H5F.reopen", H5IdKind::File);
    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::File;
    hp->fileBox = orig.fileBox;
    hp->objPath = keel::String::from("/", mr);
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5f_close(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.close");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.close", H5IdKind::File);
    p.closeNow();
}

void h5f_flush(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5F.flush");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.flush");
    (void)resolveConstOrInt(args[1], "H5F.flush");
    if (p.fileBox && p.fileBox->file.is_open()) {
        auto err = p.fileBox->file.flush();
        if (err.is_err()) throwFromKeelError("H5F.flush", err);
    }
}

void h5f_is_hdf5(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.is_hdf5");
    const keel::String path = requireScalarText(args[0], "H5F.is_hdf5", "filename");
    auto resolved = ctx.engine->resolvePath(path.as_ref());
    if (!resolved.fs || !resolved.fs->exists(resolved.path.as_ref())) {
        throwH5Error("H5F.is_hdf5", keel::format("file '{}' does not exist", path.as_ref()), "fileNotFound");
    }
    auto reader = resolved.fs->openRead(resolved.path.as_ref());
    const bool ok = reader && keel::hdf5::File::is_hdf5(*reader);
    outs[0] = Value::scalar(ok ? 1.0 : 0.0, ctx.engine->allocator());
}

void h5f_get_filesize(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_filesize");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_filesize", H5IdKind::File);
    outs[0] = Value::scalar(keel::as<keel::f64>(p.fileBox->file.info().file_byte_size), ctx.engine->allocator());
}

void h5f_get_freespace(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_freespace");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_freespace", H5IdKind::File);
    const auto fi = p.fileBox->file.info();
    const keel::u64 freeBytes = (fi.file_byte_size > fi.eoa) ? (fi.file_byte_size - fi.eoa) : 0u;
    outs[0] = Value::scalar(keel::as<keel::f64>(freeBytes), ctx.engine->allocator());
}

void h5f_get_intent(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_intent");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_intent", H5IdKind::File);
    keel::u32 flags = p.fileBox->writable ? 1u : 0u;
    if (p.fileBox->swmrWrite) flags |= 32u;
    outs[0] = Value::scalar(keel::as<keel::f64>(flags), ctx.engine->allocator());
}

void h5f_get_name(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_name");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_name");
    if (!p.fileBox) throwH5Error("H5F.get_name", "not associated with a file");
    outs[0] = Value::fromString(p.fileBox->path.as_ref(), ctx.engine->allocator());
}

void h5f_get_create_plist(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_create_plist");
    auto *mr = ctx.engine->allocator();
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_create_plist", H5IdKind::File);
    const auto fi = p.fileBox->file.info();
    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::PropList;
    hp->plist.cls = PListKind::FileCreate;
    hp->plist.fcpl.userblock_size = fi.userblock_size;
    hp->plist.fcpl.sizeof_addr = fi.sizeof_addr;
    hp->plist.fcpl.sizeof_size = fi.sizeof_size;
    hp->plist.fcpl.superblock_version_override = fi.superblock_version;
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5f_get_access_plist(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_access_plist");
    auto *mr = ctx.engine->allocator();
    (void)requireValidH5Id(args[0], "H5F.get_access_plist", H5IdKind::File);
    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::PropList;
    hp->plist.cls = PListKind::FileAccess;
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5f_get_info(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_info");
    auto *mr = ctx.engine->allocator();
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_info");
    if (!p.fileBox) throwH5Error("H5F.get_info", "not associated with a file");
    const auto fi = p.fileBox->file.info();

    Value superSt = Value::structure(mr);
    superSt.setField(0, "version", Value::scalar(keel::as<keel::f64>(fi.superblock_version), mr));
    superSt.setField(0, "super_size", Value::scalar(48.0, mr));
    superSt.setField(0, "super_ext_size", Value::scalar(0.0, mr));

    Value freeSt = Value::structure(mr);
    freeSt.setField(0, "version", Value::scalar(0.0, mr));
    freeSt.setField(0, "meta_size", Value::scalar(0.0, mr));
    freeSt.setField(0, "tot_space", Value::scalar(0.0, mr));

    Value sohmSt = Value::structure(mr);
    sohmSt.setField(0, "version", Value::scalar(0.0, mr));
    sohmSt.setField(0, "hdr_size", Value::scalar(0.0, mr));

    Value out = Value::structure(mr);
    out.setField(0, "super", keel::move(superSt));
    out.setField(0, "free", keel::move(freeSt));
    out.setField(0, "sohm", keel::move(sohmSt));
    outs[0] = keel::move(out);
}

bool matchesObjTypesMask(const H5IdPayload &h, keel::i64 mask) noexcept
{
    if (!h.isValid()) return false;
    switch (h.kind) {
        case H5IdKind::File:     return (mask & 0x01) != 0;
        case H5IdKind::Dataset:  return (mask & 0x02) != 0;
        case H5IdKind::Group:    return (mask & 0x04) != 0;
        case H5IdKind::Datatype: return h.isCommittedType && ((mask & 0x08) != 0);
        case H5IdKind::Attr:     return (mask & 0x10) != 0;
        default:                 return false;
    }
}

void h5f_get_obj_count(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5F.get_obj_count");
    const keel::i64 typesMask = resolveConstOrInt(args[1], "H5F.get_obj_count");
    if (const H5IdPayload *fp = tryGetH5Id(args[0])) {
        if (!fp->isValid() || fp->kind != H5IdKind::File || !fp->fileBox) {
            throwH5Error("H5F.get_obj_count", "expected a valid file identifier");
        }
        keel::usize cnt = 0u;
        for (keel::usize i = 0; i < fp->fileBox->openHandles.size(); ++i) {
            const H5IdPayload *h = fp->fileBox->openHandles[i];
            if (h && matchesObjTypesMask(*h, typesMask)) ++cnt;
        }
        outs[0] = Value::scalar(keel::as<keel::f64>(cnt), ctx.engine->allocator());
        return;
    }
    (void)resolveConstOrInt(args[0], "H5F.get_obj_count");
    outs[0] = Value::scalar(0.0, ctx.engine->allocator());
}

void h5f_get_obj_ids(keel::ArrayRef<Value> args, keel::usize nargout, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 3u, 3u, "H5F.get_obj_ids");
    auto *mr = ctx.engine->allocator();
    const keel::i64 typesMask = resolveConstOrInt(args[1], "H5F.get_obj_ids");
    const keel::i64 maxObjsSigned = resolveConstOrInt(args[2], "H5F.get_obj_ids");
    const keel::usize maxObjs = (maxObjsSigned < 0) ? 65536u : keel::as<keel::usize>(maxObjsSigned);

    keel::Array<const H5IdPayload *> matched(mr);
    if (const H5IdPayload *fp = tryGetH5Id(args[0])) {
        if (!fp->isValid() || fp->kind != H5IdKind::File || !fp->fileBox) {
            throwH5Error("H5F.get_obj_ids", "expected a valid file identifier");
        }
        const keel::usize origLen = fp->fileBox->openHandles.size();
        for (keel::usize i = 0; i < origLen && matched.size() < maxObjs; ++i) {
            const H5IdPayload *h = fp->fileBox->openHandles[i];
            if (h && matchesObjTypesMask(*h, typesMask)) matched.push_back(h);
        }
    }

    outs[0] = Value::scalar(keel::as<keel::f64>(matched.size()), mr);
    if (nargout >= 2u && outs.size() >= 2u) {
        if (matched.empty()) {
            outs[1] = Value::Empty;
        } else if (matched.size() == 1u) {
            outs[1] = reopenHandleForPayload(*matched[0], mr);
        } else {
            Value list = Value::cell(1u, matched.size(), mr);
            for (keel::usize i = 0; i < matched.size(); ++i) {
                list.cellAt(i) = reopenHandleForPayload(*matched[i], mr);
            }
            outs[1] = keel::move(list);
        }
    }
}

void h5f_get_mdc_config(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_mdc_config");
    auto *mr = ctx.engine->allocator();
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.get_mdc_config", H5IdKind::File);
    if (p.fileBox->mdcConfig.isStruct()) {
        outs[0] = p.fileBox->mdcConfig;
    } else {
        outs[0] = buildDefaultMdcConfigStruct(mr);
    }
}

void h5f_set_mdc_config(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5F.set_mdc_config");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.set_mdc_config", H5IdKind::File);
    if (!args[1].isStruct()) throwH5Error("H5F.set_mdc_config", "config must be a struct");
    p.fileBox->mdcConfig = args[1];
}

void h5f_get_mdc_hit_rate(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_mdc_hit_rate");
    (void)requireValidH5Id(args[0], "H5F.get_mdc_hit_rate", H5IdKind::File);
    outs[0] = Value::scalar(1.0, ctx.engine->allocator());
}

void h5f_get_mdc_size(keel::ArrayRef<Value> args, keel::usize nargout, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_mdc_size");
    auto *mr = ctx.engine->allocator();
    (void)requireValidH5Id(args[0], "H5F.get_mdc_size", H5IdKind::File);
    outs[0] = Value::scalar(33554432.0, mr);
    if (nargout >= 2u && outs.size() >= 2u) outs[1] = Value::scalar(335544.0, mr);
    if (nargout >= 3u && outs.size() >= 3u) outs[2] = Value::scalar(0.0, mr);
    if (nargout >= 4u && outs.size() >= 4u) outs[3] = Value::scalar(0.0, mr);
}

void h5f_get_metadata_read_retry_info(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs,
                                      CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.get_metadata_read_retry_info");
    auto *mr = ctx.engine->allocator();
    (void)requireValidH5Id(args[0], "H5F.get_metadata_read_retry_info", H5IdKind::File);
    Value cell = Value::cell(21u, 1u, mr);
    for (keel::usize i = 0; i < 21u; ++i) cell.cellAt(i) = Value::Empty;
    outs[0] = keel::move(cell);
}

void h5f_start_swmr_write(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5F.start_swmr_write");
    H5IdPayload &p = requireValidH5Id(args[0], "H5F.start_swmr_write", H5IdKind::File);
    if (!p.fileBox->writable) throwH5Error("H5F.start_swmr_write", "file is not open for writing");
    auto err = p.fileBox->file.flush();
    if (err.is_err()) throwFromKeelError("H5F.start_swmr_write", err);
    p.fileBox->swmrWrite = true;
}

void h5f_mount(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &ctx)
{
    checkH5Nargin(args.size(), 3u, 4u, "H5F.mount");
    auto *mr = ctx.engine->allocator();
    auto [parentBox, parentGrp] = resolveGroupLocation(args[0], "H5F.mount");
    const keel::String name = requireScalarText(args[1], "H5F.mount", "name");
    H5IdPayload &childFile = requireValidH5Id(args[2], "H5F.mount", H5IdKind::File);
    auto mGrp = parentGrp.open_group(name.as_ref());
    if (!mGrp.is_ok()) throwFromKeelError("H5F.mount", mGrp.error(), name.as_ref());

    MountedFileEntry m(mr);
    m.parentGroupAddr = mGrp->addr();
    m.mountName = name.clone(mr);
    m.childFile = childFile.fileBox;
    parentBox->mounts.push_back(keel::move(m));
}

void h5f_unmount(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5F.unmount");
    auto *mr = ctx.engine->allocator();
    const keel::String name = requireScalarText(args[1], "H5F.unmount", "name");
    keel::String parentDir(mr);
    keel::String leafName = name.clone(mr);
    keel::StringRef nmRef = name.as_ref();
    while (nmRef.size() > 1u && nmRef[nmRef.size() - 1u] == '/') nmRef = nmRef.substr(0u, nmRef.size() - 1u);
    keel::usize lastSlash = nmRef.size();
    for (keel::usize i = 0u; i < nmRef.size(); ++i) {
        if (nmRef[i] == '/') lastSlash = i;
    }
    keel::Arc<SharedFileBox> parentBox;
    keel::hdf5::Group parentGrp;
    if (lastSlash < nmRef.size()) {
        parentDir = keel::String::from((lastSlash == 0u) ? keel::StringRef("/") : nmRef.substr(0u, lastSlash), mr);
        leafName = keel::String::from(nmRef.substr(lastSlash + 1u), mr);
        auto t = resolveGroupAndRelPath(args[0], parentDir.as_ref(), "H5F.unmount", /*followLeafMount=*/true, mr);
        parentBox = keel::move(t.fileBox);
        parentGrp = (t.relPath.as_ref() == ".")
                        ? parentBox->file.deref_group(keel::hdf5::ObjectRef{t.baseGroup.addr()}).value()
                        : t.baseGroup.open_group(t.relPath.as_ref()).value();
    } else {
        auto [b, g] = resolveGroupLocation(args[0], "H5F.unmount", nullptr, /*followMount=*/false);
        parentBox = keel::move(b);
        parentGrp = keel::move(g);
    }

    auto mGrp = (leafName.empty() || leafName == ".")
                    ? parentBox->file.deref_group(keel::hdf5::ObjectRef{parentGrp.addr()})
                    : parentGrp.open_group(leafName.as_ref());
    if (!mGrp.is_ok()) throwFromKeelError("H5F.unmount", mGrp.error(), name.as_ref());

    for (keel::usize i = 0; i < parentBox->mounts.size(); ++i) {
        if (parentBox->mounts[i].parentGroupAddr == mGrp->addr()) {
            parentBox->mounts[i] = keel::move(parentBox->mounts.back());
            parentBox->mounts.pop_back();
            return;
        }
    }
    throwH5Error("H5F.unmount", "no file mounted at specified group", "notMounted");
}

void h5g_create(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    if (args.size() != 2u && args.size() != 3u && args.size() != 5u) {
        throwH5Error("H5G.create", "expected 2, 3, or 5 arguments", "wrongNumArgs");
    }
    auto *mr = ctx.engine->allocator();
    const keel::String name = requireScalarText(args[1], "H5G.create", "name");
    auto tgt = resolveGroupAndRelPath(args[0], name.as_ref(), "H5G.create", /*followLeafMount=*/false, mr);

    keel::hdf5::LinkCreateProps lcpl{};
    keel::hdf5::GroupCreateProps gcpl{};
    if (args.size() == 5u) {
        if (const auto *lp = resolveOptionalPlist(args[2], PListKind::LinkCreate, "H5G.create")) lcpl = lp->lcpl;
        if (const auto *gp = resolveOptionalPlist(args[3], PListKind::GroupCreate, "H5G.create")) gcpl = gp->gcpl;
    }

    auto gRes = tgt.baseGroup.create_group(tgt.relPath.as_ref(), lcpl, gcpl);
    if (!gRes.is_ok()) throwFromKeelError("H5G.create", gRes.error(), name.as_ref());

    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::Group;
    hp->fileBox = keel::move(tgt.fileBox);
    hp->objPath = keel::move(tgt.fullLogicalPath);
    hp->group = keel::move(gRes.value());
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5g_open(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 3u, "H5G.open");
    auto *mr = ctx.engine->allocator();
    const keel::String name = requireScalarText(args[1], "H5G.open", "name");
    auto tgt = resolveGroupAndRelPath(args[0], name.as_ref(), "H5G.open", /*followLeafMount=*/true, mr);

    auto gRes = (tgt.relPath.as_ref() == ".")
                    ? tgt.fileBox->file.deref_group(keel::hdf5::ObjectRef{tgt.baseGroup.addr()})
                    : tgt.baseGroup.open_group(tgt.relPath.as_ref());
    if (!gRes.is_ok()) throwFromKeelError("H5G.open", gRes.error(), name.as_ref());

    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::Group;
    hp->fileBox = keel::move(tgt.fileBox);
    hp->objPath = keel::move(tgt.fullLogicalPath);
    hp->group = keel::move(gRes.value());
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5g_close(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.close");
    requireValidH5Id(args[0], "H5G.close", H5IdKind::Group).closeNow();
}

void h5g_flush(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.flush");
    H5IdPayload &g = requireValidH5Id(args[0], "H5G.flush", H5IdKind::Group);
    if (g.fileBox && g.fileBox->file.is_open()) {
        auto err = g.fileBox->file.flush();
        if (err.is_err()) throwFromKeelError("H5G.flush", err);
    }
}

void h5g_refresh(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.refresh");
    (void)requireValidH5Id(args[0], "H5G.refresh", H5IdKind::Group);
}

void h5g_get_info(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.get_info");
    auto *mr = ctx.engine->allocator();
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_info", nullptr, /*followMount=*/false);
    auto giRes = grp.info();
    if (!giRes.is_ok()) throwFromKeelError("H5G.get_info", giRes.error());

    bool isMounted = false;
    for (keel::usize i = 0; i < fbox->mounts.size(); ++i) {
        if (fbox->mounts[i].parentGroupAddr == grp.addr()) isMounted = true;
    }

    Value st = Value::structure(mr);
    st.setField(0, "storage_type", Value::scalar(giRes->dense_storage ? 2.0 : 1.0, mr));
    st.setField(0, "nlinks", Value::scalar(keel::as<keel::f64>(giRes->num_links), mr));
    st.setField(0, "max_corder", Value::scalar(keel::as<keel::f64>(giRes->max_creation_order), mr));
    st.setField(0, "mounted", Value::scalar(isMounted ? 1.0 : 0.0, mr));
    outs[0] = keel::move(st);
}

void h5g_get_create_plist(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.get_create_plist");
    auto *mr = ctx.engine->allocator();
    (void)requireValidH5Id(args[0], "H5G.get_create_plist", H5IdKind::Group);
    auto hp = keel::make_arc_in<H5IdPayload>(mr, mr);
    hp->kind = H5IdKind::PropList;
    hp->plist.cls = PListKind::GroupCreate;
    outs[0] = wrapH5Payload(keel::move(hp), mr);
}

void h5g_set_comment(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 3u, 3u, "H5G.set_comment");
    H5IdPayload &loc = requireValidH5Id(args[0], "H5G.set_comment");
    const keel::String name = requireScalarText(args[1], "H5G.set_comment", "name");
    const keel::String comment = requireScalarText(args[2], "H5G.set_comment", "comment");
    keel::hdf5::Addr addr = keel::hdf5::kUndefAddr;
    if (name.empty() || name == ".") {
        addr = extractPayloadObjectAddr(loc, "H5G.set_comment");
    } else {
        auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.set_comment");
        (void)fbox;
        auto oi = grp.child_object_info(name.as_ref());
        if (!oi.is_ok()) throwFromKeelError("H5G.set_comment", oi.error(), name.as_ref());
        addr = oi->addr;
    }
    auto err = loc.fileBox->file.set_object_comment(addr, comment.as_ref());
    if (err.is_err()) throwFromKeelError("H5G.set_comment", err);
}

void h5g_get_comment(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5G.get_comment");
    auto *mr = ctx.engine->allocator();
    H5IdPayload &loc = requireValidH5Id(args[0], "H5G.get_comment");
    const keel::String name = requireScalarText(args[1], "H5G.get_comment", "name");
    keel::hdf5::Addr addr = keel::hdf5::kUndefAddr;
    if (name.empty() || name == ".") {
        addr = extractPayloadObjectAddr(loc, "H5G.get_comment");
    } else {
        auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_comment");
        (void)fbox;
        auto oi = grp.child_object_info(name.as_ref());
        if (!oi.is_ok()) throwFromKeelError("H5G.get_comment", oi.error(), name.as_ref());
        addr = oi->addr;
    }
    auto cRes = loc.fileBox->file.get_object_comment(addr, mr);
    if (!cRes.is_ok()) throwFromKeelError("H5G.get_comment", cRes.error());
    outs[0] = Value::fromString(cRes->as_ref(), mr);
}

void h5g_get_linkval(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5G.get_linkval");
    auto *mr = ctx.engine->allocator();
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_linkval");
    (void)fbox;
    const keel::String name = requireScalarText(args[1], "H5G.get_linkval", "name");
    auto li = grp.link_info(name.as_ref(), mr);
    if (!li.is_ok()) throwFromKeelError("H5G.get_linkval", li.error(), name.as_ref());
    if (li->type != keel::hdf5::LinkType::Soft) {
        throwH5Error("H5G.get_linkval", "specified link is not a symbolic soft link");
    }
    outs[0] = Value::fromString(li->soft_target.as_ref(), mr);
}

void h5g_get_num_objs(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 1u, 1u, "H5G.get_num_objs");
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_num_objs");
    (void)fbox;
    auto gi = grp.info();
    if (!gi.is_ok()) throwFromKeelError("H5G.get_num_objs", gi.error());
    outs[0] = Value::scalar(keel::as<keel::f64>(gi->num_links), ctx.engine->allocator());
}

void h5g_get_objname_by_idx(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5G.get_objname_by_idx");
    auto *mr = ctx.engine->allocator();
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_objname_by_idx");
    (void)fbox;
    const keel::usize idx = keel::as<keel::usize>(args[1].toScalar());
    auto links = grp.list_links(keel::hdf5::IndexField::Name, keel::hdf5::IterOrder::Increasing, mr);
    if (!links.is_ok() || idx >= links->size()) throwH5Error("H5G.get_objname_by_idx", "index out of range");
    outs[0] = Value::fromString((*links)[idx].name.as_ref(), mr);
}

void h5g_get_objtype_by_idx(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5G.get_objtype_by_idx");
    auto *mr = ctx.engine->allocator();
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_objtype_by_idx");
    const keel::usize idx = keel::as<keel::usize>(args[1].toScalar());
    auto links = grp.list_links(keel::hdf5::IndexField::Name, keel::hdf5::IterOrder::Increasing, mr);
    if (!links.is_ok() || idx >= links->size()) throwH5Error("H5G.get_objtype_by_idx", "index out of range");

    const auto &li = (*links)[idx];
    if (li.type == keel::hdf5::LinkType::Soft) {
        outs[0] = Value::scalar(3.0, mr);
        return;
    }
    auto oi = fbox->file.deref_info(keel::hdf5::ObjectRef{li.target_addr});
    keel::f64 code = -1.0;
    if (oi.is_ok()) {
        if (oi->type == keel::hdf5::ObjectType::Group) code = 0.0;
        else if (oi->type == keel::hdf5::ObjectType::Dataset) code = 1.0;
        else if (oi->type == keel::hdf5::ObjectType::CommittedDatatype) code = 2.0;
    }
    outs[0] = Value::scalar(code, mr);
}

void h5g_get_objinfo(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 3u, 3u, "H5G.get_objinfo");
    auto *mr = ctx.engine->allocator();
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.get_objinfo");
    (void)fbox;
    const keel::String name = requireScalarText(args[1], "H5G.get_objinfo", "name");
    const bool follow = args[2].isLogical() ? args[2].toBool() : (args[2].toScalar() != 0.0);

    Value st = Value::structure(mr);
    if (!follow && name != "." && !name.empty()) {
        if (auto li = grp.link_info(name.as_ref(), mr); li.is_ok() && li->type == keel::hdf5::LinkType::Soft) {
            st.setField(0, "fileno", Value::matrix(1u, 2u, ValueType::DOUBLE, mr));
            st.setField(0, "objno", Value::matrix(1u, 2u, ValueType::DOUBLE, mr));
            st.setField(0, "nlink", Value::scalar(1.0, mr));
            st.setField(0, "type", Value::scalar(3.0, mr));
            st.setField(0, "mtime", Value::scalar(0.0, mr));
            st.setField(0, "linklen", Value::scalar(keel::as<keel::f64>(li->soft_target.size() + 1u), mr));
            outs[0] = keel::move(st);
            return;
        }
    }

    auto oi = (name.empty() || name == ".") ? grp.object_info() : grp.child_object_info(name.as_ref());
    if (!oi.is_ok()) throwFromKeelError("H5G.get_objinfo", oi.error(), name.as_ref());

    keel::f64 h5gType = -1.0;
    if (oi->type == keel::hdf5::ObjectType::Group) h5gType = 0.0;
    else if (oi->type == keel::hdf5::ObjectType::Dataset) h5gType = 1.0;
    else if (oi->type == keel::hdf5::ObjectType::CommittedDatatype) h5gType = 2.0;

    Value objno = Value::matrix(1u, 2u, ValueType::DOUBLE, mr);
    objno.doubleDataMut()[0] = keel::as<keel::f64>(oi->addr & 0xFFFFFFFFULL);
    objno.doubleDataMut()[1] = keel::as<keel::f64>(oi->addr >> 32u);

    st.setField(0, "fileno", Value::matrix(1u, 2u, ValueType::DOUBLE, mr));
    st.setField(0, "objno", keel::move(objno));
    st.setField(0, "nlink", Value::scalar(keel::as<keel::f64>(oi->ref_count), mr));
    st.setField(0, "type", Value::scalar(h5gType, mr));
    st.setField(0, "mtime", Value::scalar(keel::as<keel::f64>(oi->mtime), mr));
    st.setField(0, "linklen", Value::scalar(0.0, mr));
    outs[0] = keel::move(st);
}

void h5g_iterate(keel::ArrayRef<Value> args, keel::usize nargout, keel::MutArrayRef<Value> outs, CallContext &ctx)
{
    checkH5Nargin(args.size(), 4u, 4u, "H5G.iterate");
    auto *mr = ctx.engine->allocator();
    auto [fbox, baseGrp] = resolveGroupLocation(args[0], "H5G.iterate");
    const keel::String grpName = requireScalarText(args[1], "H5G.iterate", "name");
    const keel::usize startIdx = args[2].isEmpty() ? 0u : keel::as<keel::usize>(args[2].toScalar());
    const Value &cbHandle = args[3];

    keel::hdf5::Group targetGrp = (grpName.empty() || grpName == ".") ? keel::move(baseGrp)
                                                                      : baseGrp.open_group(grpName.as_ref()).value();
    auto links = targetGrp.list_links(keel::hdf5::IndexField::Name, keel::hdf5::IterOrder::Increasing, mr);
    if (!links.is_ok()) throwFromKeelError("H5G.iterate", links.error());

    auto gWrap = keel::make_arc_in<H5IdPayload>(mr, mr);
    gWrap->kind = H5IdKind::Group;
    gWrap->fileBox = keel::move(fbox);
    gWrap->group = keel::move(targetGrp);
    Value grpIdVal = wrapH5Payload(keel::move(gWrap), mr);

    keel::f64 status = 0.0;
    keel::usize idxOut = startIdx;
    for (keel::usize i = startIdx; i < links->size(); ++i) {
        idxOut = i + 1u;
        Value cbArgs[2] = {grpIdVal, Value::fromString((*links)[i].name.as_ref(), mr)};
        auto cbOuts = ctx.engine->callFunctionHandleMulti(cbHandle, keel::ArrayRef<Value>(cbArgs, 2u), 1u, ctx.env);
        if (!cbOuts.empty()) status = cbOuts[0].toScalar();
        if (status < 0.0) throwH5Error("H5G.iterate", "callback returned negative status");
        if (status > 0.0) break;
    }
    outs[0] = Value::scalar(status, mr);
    if (nargout >= 2u && outs.size() >= 2u) outs[1] = Value::scalar(keel::as<keel::f64>(idxOut), mr);
}

void h5g_link2(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 5u, 5u, "H5G.link2");
    const keel::i64 ltype = resolveConstOrInt(args[2], "H5G.link2");
    const keel::String curName = requireScalarText(args[1], "H5G.link2", "current_name");
    const keel::String newName = requireScalarText(args[4], "H5G.link2", "new_name");

    if (ltype == 1) {
        keel::hdf5::Group dstGrp = (tryGetH5Id(args[3]) == nullptr && resolveConstOrInt(args[3], "H5G.link2") == 0)
                                       ? resolveGroupLocation(args[0], "H5G.link2").second
                                       : resolveGroupLocation(args[3], "H5G.link2").second;
        auto err = dstGrp.create_soft_link(newName.as_ref(), curName.as_ref());
        if (err.is_err()) throwFromKeelError("H5G.link2", err);
    } else {
        auto [srcBox, srcGrp] = resolveGroupLocation(args[0], "H5G.link2");
        keel::hdf5::Group dstGrp = (tryGetH5Id(args[3]) == nullptr && resolveConstOrInt(args[3], "H5G.link2") == 0)
                                       ? srcBox->file.deref_group(keel::hdf5::ObjectRef{srcGrp.addr()}).value()
                                       : resolveGroupLocation(args[3], "H5G.link2").second;
        auto err = dstGrp.create_hard_link(newName.as_ref(), srcGrp, curName.as_ref());
        if (err.is_err()) throwFromKeelError("H5G.link2", err);
    }
}

void h5g_move2(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 4u, 4u, "H5G.move2");
    auto [srcBox, srcGrp] = resolveGroupLocation(args[0], "H5G.move2");
    const keel::String srcName = requireScalarText(args[1], "H5G.move2", "src_name");
    keel::hdf5::Group dstGrp = (tryGetH5Id(args[2]) == nullptr && resolveConstOrInt(args[2], "H5G.move2") == 0)
                                   ? srcBox->file.deref_group(keel::hdf5::ObjectRef{srcGrp.addr()}).value()
                                   : resolveGroupLocation(args[2], "H5G.move2").second;
    const keel::String dstName = requireScalarText(args[3], "H5G.move2", "dst_name");
    auto err = srcGrp.move_link(srcName.as_ref(), dstGrp, dstName.as_ref());
    if (err.is_err()) throwFromKeelError("H5G.move2", err);
}

void h5g_unlink(keel::ArrayRef<Value> args, keel::usize, keel::MutArrayRef<Value>, CallContext &)
{
    checkH5Nargin(args.size(), 2u, 2u, "H5G.unlink");
    auto [fbox, grp] = resolveGroupLocation(args[0], "H5G.unlink");
    (void)fbox;
    const keel::String nm = requireScalarText(args[1], "H5G.unlink", "name");
    auto err = grp.delete_link(nm.as_ref());
    if (err.is_err()) throwFromKeelError("H5G.unlink", err);
}

constexpr BuiltinEntry kH5FgEntries[] = {
    {"H5F.create",                       &h5f_create},
    {"H5F.open",                         &h5f_open},
    {"H5F.reopen",                       &h5f_reopen},
    {"H5F.close",                        &h5f_close},
    {"H5F.flush",                        &h5f_flush},
    {"H5F.is_hdf5",                      &h5f_is_hdf5},
    {"H5F.get_filesize",                 &h5f_get_filesize},
    {"H5F.get_freespace",                &h5f_get_freespace},
    {"H5F.get_intent",                   &h5f_get_intent},
    {"H5F.get_name",                     &h5f_get_name},
    {"H5F.get_create_plist",             &h5f_get_create_plist},
    {"H5F.get_access_plist",             &h5f_get_access_plist},
    {"H5F.get_info",                     &h5f_get_info},
    {"H5F.get_obj_count",                &h5f_get_obj_count},
    {"H5F.get_obj_ids",                  &h5f_get_obj_ids},
    {"H5F.get_mdc_config",               &h5f_get_mdc_config},
    {"H5F.set_mdc_config",               &h5f_set_mdc_config},
    {"H5F.get_mdc_hit_rate",             &h5f_get_mdc_hit_rate},
    {"H5F.get_mdc_size",                 &h5f_get_mdc_size},
    {"H5F.get_metadata_read_retry_info", &h5f_get_metadata_read_retry_info},
    {"H5F.start_swmr_write",             &h5f_start_swmr_write},
    {"H5F.mount",                        &h5f_mount},
    {"H5F.unmount",                      &h5f_unmount},
    {"H5G.create",                       &h5g_create},
    {"H5G.open",                         &h5g_open},
    {"H5G.close",                        &h5g_close},
    {"H5G.flush",                        &h5g_flush},
    {"H5G.refresh",                      &h5g_refresh},
    {"H5G.get_info",                     &h5g_get_info},
    {"H5G.get_create_plist",             &h5g_get_create_plist},
    {"H5G.set_comment",                  &h5g_set_comment},
    {"H5G.get_comment",                  &h5g_get_comment},
    {"H5G.get_linkval",                  &h5g_get_linkval},
    {"H5G.get_num_objs",                 &h5g_get_num_objs},
    {"H5G.get_objname_by_idx",           &h5g_get_objname_by_idx},
    {"H5G.get_objtype_by_idx",           &h5g_get_objtype_by_idx},
    {"H5G.get_objinfo",                  &h5g_get_objinfo},
    {"H5G.iterate",                      &h5g_iterate},
    {"H5G.link2",                        &h5g_link2},
    {"H5G.move2",                        &h5g_move2},
    {"H5G.unlink",                       &h5g_unlink},
};

} // namespace

void registerHdf5LowFg(PluginContext &ctx)
{
    ctx.registerFunctions(keel::ArrayRef<BuiltinEntry>(kH5FgEntries, sizeof(kH5FgEntries) / sizeof(kH5FgEntries[0])));
}

} // namespace numkit::io::hdf5_low
