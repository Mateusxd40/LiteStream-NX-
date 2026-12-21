// ---- LiteStream NX: self-install of a full application update (inserted by prepare_client.py) ----
namespace {

constexpr u64 LSNX_TID = 0x05004C534E580000ULL;
const char* LSNX_PENDING = "sdmc:/switch/LiteStream-NX/pending_delete.txt";

void writeNcaRomfsRaw(nca::Header& nca_header, u8 index, const std::vector<u8>& image, BufHelper& buf) {
    auto& fs_header = nca_header.fs_header[index];
    auto& meta_info = fs_header.hash_data.integrity_meta_info;
    auto& info_level_hash = meta_info.info_level_hash;

    std::vector<u8> ivfc[IVFC_MAX_LEVEL];
    ivfc[5] = image;
    info_level_hash.levels[5].hash_data_size = image.size();
    ivfc[5].resize((image.size() + IVFC_HASH_BLOCK_SIZE - 1) / IVFC_HASH_BLOCK_SIZE * IVFC_HASH_BLOCK_SIZE, 0);

    for (int level = 4; level >= 0; level--) {
        ivfc[level] = createIvfcLevel(ivfc[level + 1]);
        info_level_hash.levels[level].hash_data_size = ivfc[level].size();
        info_level_hash.levels[level].block_size = 0x0E;
    }
    info_level_hash.levels[5].block_size = 0x0E;

    info_level_hash.levels[0].logical_offset = 0;
    for (int level = 1; level <= 5; level++) {
        info_level_hash.levels[level].logical_offset =
            info_level_hash.levels[level - 1].logical_offset + info_level_hash.levels[level - 1].hash_data_size;
    }

    for (const auto& level : ivfc) {
        buf.write(level.data(), level.size());
    }
    writeNcaPadding(buf);

    const auto ivfc_master_hash = buildIvfcMasterHash(ivfc[0]);
    std::memcpy(meta_info.master_hash, ivfc_master_hash.data(), sizeof(meta_info.master_hash));

    const auto section_start = index == 0 ? sizeof(nca_header) : nca_header.fs_table[index - 1].media_end_offset * 0x200;
    writeNcaSection(nca_header, index, section_start, buf.tell());
    writeNcaFsHeaderRomfs(nca_header, index);
}

std::string lsnxContentIdHex(const NcmContentId& id) {
    char hex[33];
    for (int i = 0; i < 16; i++) std::snprintf(hex + i * 2, 3, "%02x", id.c[i]);
    return std::string(hex, 32);
}

bool lsnxParseContentId(const std::string& hex, NcmContentId& id) {
    if (hex.size() < 32) return false;
    for (int i = 0; i < 16; i++) id.c[i] = (u8)std::strtoul(hex.substr(i * 2, 2).c_str(), nullptr, 16);
    return true;
}

} // namespace

// Deletes contents left over by a previous self-update (they could not be removed while running).
void lsnxCleanupOld() {
    FILE* f = std::fopen(LSNX_PENDING, "r");
    if (!f) return;
    std::vector<std::string> ids;
    char line[80];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (s.size() == 32) ids.push_back(s);
    }
    std::fclose(f);
    if (R_FAILED(ncmInitialize())) return;
    NcmContentStorage cs{};
    std::vector<std::string> left;
    if (R_SUCCEEDED(ncmOpenContentStorage(&cs, NcmStorageId_SdCard))) {
        for (auto& hex : ids) {
            NcmContentId id{};
            lsnxParseContentId(hex, id);
            bool has = false;
            if (R_SUCCEEDED(ncmContentStorageHas(&cs, &has, &id)) && has && R_FAILED(ncmContentStorageDelete(&cs, &id)))
                left.push_back(hex);
        }
        ncmContentStorageClose(&cs);
    } else {
        left = ids;
    }
    ncmExit();
    if (left.empty()) { std::remove(LSNX_PENDING); return; }
    f = std::fopen(LSNX_PENDING, "w");
    if (f) { for (auto& s : left) std::fprintf(f, "%s\n", s.c_str()); std::fclose(f); }
}

// Builds the application NCAs on the console (header key from spl) from the files in `dir`
// and installs them over the running title. Returns 0 on success, otherwise a Result.
int lsnxInstallSelf(const std::string& dir) {
    const auto main_nso = readFileBytes(dir + "/main");
    const auto romfs = readFileBytes(dir + "/romfs.bin");
    const auto nacp_bytes = readFileBytes(dir + "/control.nacp");
    const auto icon = readFileBytes(dir + "/icon.jpg");
    auto main_npdm = readFileBytes("romfs:/forwarder/exefs/main.npdm");
    if (main_nso.empty() || romfs.empty() || icon.empty() || main_npdm.empty() || nacp_bytes.size() != sizeof(NacpStruct))
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);

    Result rc = splCryptoInitialize();
    if (R_FAILED(rc)) return rc;
    Keys keys{};
    rc = deriveHeaderKey(keys);
    if (R_FAILED(rc)) { splCryptoExit(); return rc; }
    rc = ncmInitialize();
    if (R_FAILED(rc)) { splCryptoExit(); return rc; }
    rc = nsInitialize();
    if (R_FAILED(rc)) { ncmExit(); splCryptoExit(); return rc; }

    const u64 tid = LSNX_TID;
    std::vector<NcaEntry> nca_entries;

    FileEntries exefs;
    addFileEntry(exefs, "main", main_nso.data(), main_nso.size());
    addFileEntry(exefs, "main.npdm", main_npdm.data(), main_npdm.size());
    NpdmPatch npdm_patch{};
    npdm_patch.tid = tid;
    patchNpdm(exefs[1].data, npdm_patch);
    {
        BufHelper buf;
        nca::Header nca_header{};
        buf.write(&nca_header, sizeof(nca_header));
        writeNcaPfs0(nca_header, 0, exefs, PFS0_EXEFS_HASH_BLOCK_SIZE, buf);
        writeNcaRomfsRaw(nca_header, 1, romfs, buf);
        finalizeNcaHeader(nca_header, tid, keys, nca::ContentType_Program, buf);
        nca_entries.emplace_back(buf, NcmContentType_Program);
    }

    NacpStruct nacp{};
    std::memcpy(&nacp, nacp_bytes.data(), sizeof(nacp));
    NacpPatch nacp_patch{.name = "LiteStream NX", .author = "Mateusxd40", .tid = tid};
    patchNacp(nacp, nacp_patch);
    nacp.video_capture = 0x01;  // "Enabled": the app calls appletInitializeGamePlayRecording itself
    FileEntries control_romfs;
    addFileEntry(control_romfs, "/control.nacp", &nacp, sizeof(nacp));
    addFileEntry(control_romfs, "/icon_AmericanEnglish.dat", icon.data(), icon.size());
    nca_entries.emplace_back(createControlNca(tid, keys, control_romfs));

    const auto meta_entry = createMetaNca(tid, keys, NcmStorageId_SdCard, nca_entries);
    nca_entries.emplace_back(meta_entry.nca_entry);

    // contents of the version installed now: removed after the new one is registered
    std::vector<NcmContentId> old_ids;
    NcmContentMetaDatabase db{};
    if (R_SUCCEEDED(ncmOpenContentMetaDatabase(&db, NcmStorageId_SdCard))) {
        NcmContentInfo infos[8]{};
        s32 count = 0;
        if (R_SUCCEEDED(ncmContentMetaDatabaseListContentInfo(&db, &count, infos, 8, &meta_entry.content_meta_key, 0)))
            for (s32 i = 0; i < count; i++) old_ids.push_back(infos[i].content_id);
        ncmContentMetaDatabaseClose(&db);
    }

    NcmContentStorage cs{};
    rc = ncmOpenContentStorage(&cs, NcmStorageId_SdCard);
    if (R_FAILED(rc)) { nsExit(); ncmExit(); splCryptoExit(); return rc; }
    for (const auto& nca_entry : nca_entries) {
        NcmContentId content_id{};
        NcmPlaceHolderId placeholder_id{};
        std::memcpy(&content_id, nca_entry.hash, sizeof(content_id));
        bool has = false;
        if (R_SUCCEEDED(ncmContentStorageHas(&cs, &has, &content_id)) && has) continue;
        rc = ncmContentStorageGeneratePlaceHolderId(&cs, &placeholder_id);
        if (R_SUCCEEDED(rc)) {
            ncmContentStorageDeletePlaceHolder(&cs, &placeholder_id);
            rc = ncmContentStorageCreatePlaceHolder(&cs, &content_id, &placeholder_id, nca_entry.data.size());
        }
        if (R_SUCCEEDED(rc)) rc = ncmContentStorageWritePlaceHolder(&cs, &placeholder_id, 0, nca_entry.data.data(), nca_entry.data.size());
        if (R_SUCCEEDED(rc)) rc = ncmContentStorageRegister(&cs, &content_id, &placeholder_id);
        if (R_FAILED(rc)) { ncmContentStorageDeletePlaceHolder(&cs, &placeholder_id); break; }
    }
    if (R_FAILED(rc)) { ncmContentStorageClose(&cs); nsExit(); ncmExit(); splCryptoExit(); return rc; }

    rc = ncmOpenContentMetaDatabase(&db, NcmStorageId_SdCard);
    if (R_SUCCEEDED(rc)) {
        rc = ncmContentMetaDatabaseSet(&db, &meta_entry.content_meta_key, &meta_entry.content_meta_data, sizeof(meta_entry.content_meta_data));
        if (R_SUCCEEDED(rc)) rc = ncmContentMetaDatabaseCommit(&db);
        ncmContentMetaDatabaseClose(&db);
    }
    if (R_SUCCEEDED(rc)) {
        {   // ns IApplicationManager::DeleteApplicationRecord (cmd 27)
            Service app_manager{};
            if (R_SUCCEEDED(nsGetApplicationManagerInterface(&app_manager))) {
                serviceDispatchIn(&app_manager, 27, tid);
                serviceClose(&app_manager);
            }
        }
        rc = pushApplicationRecord(tid, &meta_entry.content_storage_record, 1);
        if (R_SUCCEEDED(rc)) invalidateApplicationControlCache(tid);
    }

    if (R_SUCCEEDED(rc)) {
        // remove what the old version used; the running program may be locked, retry on next start
        FILE* pending = nullptr;
        for (auto& id : old_ids) {
            bool is_new = false;
            for (auto& e : nca_entries) if (std::memcmp(&id, e.hash, sizeof(id)) == 0) is_new = true;
            if (is_new) continue;
            if (R_FAILED(ncmContentStorageDelete(&cs, &id))) {
                if (!pending) pending = std::fopen(LSNX_PENDING, "a");
                if (pending) std::fprintf(pending, "%s\n", lsnxContentIdHex(id).c_str());
            }
        }
        if (pending) std::fclose(pending);
    }
    ncmContentStorageClose(&cs);
    nsExit();
    ncmExit();
    splCryptoExit();
    return R_SUCCEEDED(rc) ? 0 : (int)rc;
}
// ---- end LiteStream NX ----

