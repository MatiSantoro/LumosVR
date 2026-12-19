#pragma once
#include <functional>
#include <cstring>
#include "gesture.h"

struct Anchors {
    struct Slot {
        std::string uuid;
        XrSpace space{};
        bool locatable = false;
    };
    std::vector<Slot> slots;
    XrInstance instance{};
    XrSession session{};
    XrSpace local{};
    XrAsyncRequestIdFB request{};
    XrAsyncRequestIdFB queryRequest{};
    bool restorePending = false;
    XrTime queryStarted = 0, retryAt = 0;
    int restoreExpected = 0, restoreFound = 0;
    int pending = -1;
    XrSpace created{};
    bool saving = false;
    std::function<bool(int, std::string)> remember;
    std::function<void(bool)> done;

    static std::string hex(const XrUuidEXT& id) {
        char str[33];
        for (int i = 0; i < 16; i++)
            snprintf(str + i * 2, 3, "%02x", id.data[i]);
        return str;
    }
    int savedCount() const {
        return std::count_if(slots.begin(), slots.end(), [](const Slot& slot) { return slot.uuid.size() == 32; });
    }
    void restore(XrTime time) {
        queryStarted = time;
        retryAt = time + 15000000000LL;
        std::vector<XrUuidEXT> ids;
        for (auto& slot : slots) {
            if (slot.space || slot.uuid.size() != 32)
                continue;
            XrUuidEXT id{};
            for (int i = 0; i < 16; i++)
                sscanf(slot.uuid.c_str() + i * 2, "%2hhx", &id.data[i]);
            ids.push_back(id);
            if (ids.size() == 50) break;
        }
        LOG_INFO("Restoring %zu saved light anchors", ids.size());
        restoreExpected = ids.size();
        restoreFound = 0;
        if (ids.empty()) return;
        XrSpaceUuidFilterInfoFB filter{XR_TYPE_SPACE_UUID_FILTER_INFO_FB};
        filter.uuids = ids.data();
        filter.uuidCount = ids.size();
        XrSpaceQueryInfoFB query{XR_TYPE_SPACE_QUERY_INFO_FB};
        XrSpaceStorageLocationFilterInfoFB storage{XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB, &filter};
        storage.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
        query.filter = (XrSpaceFilterInfoBaseHeaderFB*)&storage;
        query.maxResultCount = ids.size();
        query.queryAction = XR_SPACE_QUERY_ACTION_LOAD_FB;
        restorePending = true;
        auto code = FN(xrQuerySpacesFB)(session, (XrSpaceQueryInfoBaseHeaderFB*)&query, &queryRequest);
        if (XR_FAILED(code)) {
            restorePending = false;
            LOG_ERROR("Anchor query failed (%d)", code);
        } else {
            LOG_INFO("Anchor restore query started (%llu)", (unsigned long long)queryRequest);
        }
    }
    void place(int index, V p, XrTime time) {
        if (pending >= 0)
            return;
        pending = index;
        LOG_INFO("Placing light anchor %d", index);
        XrSpatialAnchorCreateInfoFB info{XR_TYPE_SPATIAL_ANCHOR_CREATE_INFO_FB};
        info.space = local;
        info.time = time;
        info.poseInSpace = {{0, 0, 0, 1}, {p.x, p.y, p.z}};
        XrResult code = FN(xrCreateSpatialAnchorFB)(session, &info, &request);
        if (XR_FAILED(code))
            fail(code);
    }
    void fail(XrResult result) {
        LOG_ERROR("Anchor operation failed (%d)", result);
        if (created)
            xrDestroySpace(created);
        created = {};
        pending = -1;
        saving = false;
        done(false);
    }
    XrResult enable(XrSpace space, XrSpaceComponentTypeFB type) {
        XrSpaceComponentStatusFB status{XR_TYPE_SPACE_COMPONENT_STATUS_FB};
        auto code = FN(xrGetSpaceComponentStatusFB)(space, type, &status);
        if (XR_FAILED(code) || status.enabled)
            return code;
        if (!status.changePending) {
            XrSpaceComponentStatusSetInfoFB set{XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB};
            set.componentType = type;
            set.enabled = XR_TRUE;
            XrAsyncRequestIdFB id;
            code = FN(xrSetSpaceComponentStatusFB)(space, &set, &id);
            if (XR_FAILED(code))
                return code;
        }
        return XR_TIMEOUT_EXPIRED;
    }
    void locate(XrTime time, std::vector<Light>& lights) {
        if (restorePending && time - queryStarted > 8000000000LL) {
            LOG_ERROR("Anchor restore timed out");
            restorePending = false;
        }
        if (!restorePending && pending < 0 && time >= retryAt) {
            retryAt = time + 15000000000LL;
            if (std::any_of(slots.begin(), slots.end(), [](const Slot& s) {
                    return !s.space && s.uuid.size() == 32;
                })) restore(time);
        }
        if (created && !saving) {
            auto code = enable(created, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
            if (code == XR_SUCCESS)
                code = enable(created, XR_SPACE_COMPONENT_TYPE_STORABLE_FB);
            if (code == XR_SUCCESS) {
                XrSpaceSaveInfoFB save{XR_TYPE_SPACE_SAVE_INFO_FB};
                save.space = created;
                save.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
                save.persistenceMode = XR_SPACE_PERSISTENCE_MODE_INDEFINITE_FB;
                saving = true;
                code = FN(xrSaveSpaceFB)(session, &save, &request);
            }
            if (XR_FAILED(code))
                fail(code);
        }
        for (int i = 0; i < (int)slots.size(); i++) {
            auto& light = lights[i];
            auto& slot = slots[i];
            bool wasPlaced = light.placed;
            light.placed = false;
            if (!slot.space)
                continue;
            if (!slot.locatable) {
                XrResult status = enable(slot.space, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
                if (status != XR_SUCCESS)
                    continue;
                slot.locatable = true;
                LOG_INFO("Restored light anchor %d is locatable", i);
            }
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            if (XR_SUCCEEDED(xrLocateSpace(slot.space, local, time, &loc)) &&
                (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
                light.pos = pos(loc.pose);
                light.placed = true;
                if (!wasPlaced) LOG_INFO("Located light anchor %d", i);
            }
        }
    }
    void event(const XrEventDataBuffer& buf) {
        if (buf.type == XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB) {
            auto& e = (const XrEventDataSpaceQueryResultsAvailableFB&)buf;
            XrSpaceQueryResultsFB results{XR_TYPE_SPACE_QUERY_RESULTS_FB};
            if (XR_FAILED(FN(xrRetrieveSpaceQueryResultsFB)(session, e.requestId, &results))) {
                LOG_ERROR("Could not retrieve saved anchors (%llu)", (unsigned long long)e.requestId);
                return;
            }
            if (!results.resultCountOutput) return;
            std::vector<XrSpaceQueryResultFB> list(results.resultCountOutput);
            results.results = list.data();
            results.resultCapacityInput = list.size();
            if (XR_FAILED(FN(xrRetrieveSpaceQueryResultsFB)(session, e.requestId, &results))) {
                LOG_ERROR("Could not load saved anchor handles (%llu)", (unsigned long long)e.requestId);
                return;
            }
            int restored = 0;
            for (unsigned i = 0; i < results.resultCountOutput; i++) {
                auto item = list[i];
                auto it = std::find_if(slots.begin(), slots.end(),
                                       [&](const Slot& s) { return s.uuid == hex(item.uuid); });
                if (it == slots.end() || it->space || e.requestId != queryRequest) {
                    xrDestroySpace(item.space);
                    continue;
                }
                it->space = item.space;
                it->locatable = false;
                restored++;
            }
            restoreFound += restored;
        } else if (buf.type == XR_TYPE_EVENT_DATA_SPACE_QUERY_COMPLETE_FB) {
            auto& e = (const XrEventDataSpaceQueryCompleteFB&)buf;
            if (e.requestId != queryRequest) return;
            restorePending = false;
            if (XR_FAILED(e.result)) LOG_ERROR("Anchor restore failed (%d)", e.result);
            LOG_INFO("Anchor restore returned %d of %d saved light anchors", restoreFound, restoreExpected);
        } else if (buf.type == XR_TYPE_EVENT_DATA_SPATIAL_ANCHOR_CREATE_COMPLETE_FB) {
            auto& e = (const XrEventDataSpatialAnchorCreateCompleteFB&)buf;
            if (e.requestId != request || pending < 0)
                return;
            if (XR_FAILED(e.result)) {
                fail(e.result);
                return;
            }
            created = e.space;
        } else if (buf.type == XR_TYPE_EVENT_DATA_SPACE_SAVE_COMPLETE_FB) {
            auto& e = (const XrEventDataSpaceSaveCompleteFB&)buf;
            if (e.requestId != request || !saving)
                return;
            if (XR_FAILED(e.result) || !remember(pending, hex(e.uuid))) {
                fail(e.result);
                return;
            }
            auto& old = slots[pending];
            if (old.space) {
                XrSpaceEraseInfoFB erase{XR_TYPE_SPACE_ERASE_INFO_FB};
                erase.space = old.space;
                erase.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
                XrAsyncRequestIdFB id;
                FN(xrEraseSpaceFB)(session, &erase, &id);
                xrDestroySpace(old.space);
            }
            old = {hex(e.uuid), created, true};
            LOG_INFO("Saved light anchor %d", pending);
            created = {};
            pending = -1;
            saving = false;
            done(true);
        }
    }
};
