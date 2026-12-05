#include "m6Equipment.hpp"

#include "m6Boundary.hpp"

#include <set>

using namespace std;

namespace ob::m6 {

Parsed<EquipmentResult> resolveEquipment(const string& laneId, CalendarDate date, const vector<string>& slotCodes,
                                         const EquipmentSettings& settings) {
    if (settings.mode != EquipmentMode::HomogeneousFixedSlots) {
        return Parsed<EquipmentResult>::failure("mode", "LEAST_COST", "X_CONFIGURATION_REFUSED: least-cost equipment is not in M6");
    }
    EquipmentResult result;
    const auto raise = [&](MessageCode code, map<string, string> evidence) {
        result.messages.push_back(Message{code, laneId, date, {}, std::move(evidence)});
        return Parsed<EquipmentResult>::success(std::move(result));
    };

    set<string> codes;
    bool defaulted = false;
    for (const string& raw : slotCodes) {
        if (raw.empty()) {
            defaulted = true;
            codes.insert(settings.defaultCode);
        } else {
            codes.insert(raw);
        }
    }
    if (codes.empty()) return Parsed<EquipmentResult>::success(std::move(result));
    if (codes.size() > 1) {
        string listed;
        for (const string& code : codes) listed += (listed.empty() ? "" : ",") + code;
        return raise(MessageCode::E_MIXED_EQUIPMENT, {{"codes", listed}});
    }
    const string code = *codes.begin();
    const auto found = settings.catalogue.find(code);
    if (found == settings.catalogue.end()) return raise(MessageCode::E_UNKNOWN_EQUIPMENT, {{"code", code}});
    const CapabilityInput& capability = found->second;

    const pair<const char*, const optional<Hundredths>*> fields[] = {{"usableLength", &capability.usableLength},
                                                                     {"usableWidth", &capability.usableWidth},
                                                                     {"insideHeight", &capability.insideHeight},
                                                                     {"payload", &capability.payload}};
    for (const auto& [field, value] : fields) {
        if (!*value) return raise(MessageCode::E_CAPABILITY_MISSING, {{"code", code}, {"field", field}});
    }
    if (capability.unlimitedCap && !capability.unlimitedCapPermitted) {
        return raise(MessageCode::E_CAPABILITY_MISSING, {{"code", code}, {"field", "unitLoadCap"}, {"reason", "unlimited not permitted"}});
    }
    if (!capability.unlimitedCap && !capability.unitLoadCapHundredths) {
        return raise(MessageCode::E_CAPABILITY_MISSING, {{"code", code}, {"field", "unitLoadCap"}});
    }
    const Parsed<TrailerProfile> profile = validatedTrailerProfile(
        TrailerProfile{code, *capability.usableLength, *capability.usableWidth, *capability.insideHeight, *capability.payload,
                       capability.unlimitedCap ? nullopt : capability.unitLoadCapHundredths, {}});
    if (!profile.ok()) return raise(MessageCode::E_CAPABILITY_MISSING, {{"code", code}, {"field", profile.error->field}, {"reason", profile.error->reason}});

    if (defaulted) result.messages.push_back(Message{MessageCode::W_DEFAULT_EQUIPMENT, laneId, date, {}, {{"code", code}}});
    result.equipment = ResolvedEquipment{code, defaulted, *profile.value, capabilityFingerprint(*profile.value)};
    return Parsed<EquipmentResult>::success(std::move(result));
}

bool payloadFits(Hundredths gross, const TrailerProfile& profile) { return fitsWithin(gross, profile.payload); }

}  // namespace ob::m6
