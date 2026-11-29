#include "m6Footprint.hpp"

#include <algorithm>
#include <initializer_list>
#include <utility>

using namespace std;

namespace ob::m6 {

namespace {

optional<string> nonPositiveField(initializer_list<pair<const char*, Hundredths>> fields) {
    for (const auto& [name, value] : fields) {
        if (value.count() <= 0) return string(name);
    }
    return nullopt;
}

}  // namespace

Parsed<EffectiveFootprint> effectiveFootprint(const FootprintSource& source) {
    if (source.itemId.empty()) return Parsed<EffectiveFootprint>::failure("itemId", "", "empty item id");
    if (!source.pallet) return Parsed<EffectiveFootprint>::failure("pallet", source.itemId, "pallet dimensions missing");
    const optional<string> badField = nonPositiveField({{"layer.length", source.layer.length},
                                                        {"layer.width", source.layer.width},
                                                        {"pallet.length", source.pallet->length},
                                                        {"pallet.width", source.pallet->width}});
    if (badField) return Parsed<EffectiveFootprint>::failure(*badField, source.itemId, "not positive");
    const Footprint footprint{max(source.layer.length, source.pallet->length),
                              max(source.layer.width, source.pallet->width)};
    return Parsed<EffectiveFootprint>::success(EffectiveFootprint{source.itemId, footprint, source.rotationAllowed});
}

vector<OrientedItem> orientedItems(const EffectiveFootprint& item, SquareFootprint rule) {
    vector<OrientedItem> result;
    result.push_back(OrientedItem{item.itemId, 0, item.footprint.width, item.footprint.length});
    const bool square = item.footprint.length == item.footprint.width;
    const bool squareGetsOne = rule == SquareFootprint::OneOrientation;
    if (item.rotationAllowed && !(square && squareGetsOne)) {
        result.push_back(OrientedItem{item.itemId, 1, item.footprint.length, item.footprint.width});
    }
    return result;
}

Parsed<TrailerProfile> validatedTrailerProfile(TrailerProfile profile) {
    if (profile.name.empty()) return Parsed<TrailerProfile>::failure("name", "", "empty profile name");
    const optional<string> badField = nonPositiveField({{"usableLength", profile.usableLength},
                                                        {"usableWidth", profile.usableWidth},
                                                        {"insideHeight", profile.insideHeight},
                                                        {"payload", profile.payload}});
    if (badField) return Parsed<TrailerProfile>::failure(*badField, profile.name, "not positive");
    if (profile.unitLoadCapHundredths && *profile.unitLoadCapHundredths <= 0) {
        return Parsed<TrailerProfile>::failure("unitLoadCapHundredths", profile.name, "not positive");
    }
    return Parsed<TrailerProfile>::success(std::move(profile));
}

Parsed<TrailerProfile> metricTrailerProfile(const MetricTrailerInput& input) {
    TrailerProfile profile{input.name, Hundredths(0), Hundredths(0), Hundredths(0),
                           input.payload, input.unitLoadCapHundredths, {}};
    const pair<const char*, int64_t> dimensions[] = {{"usableLength", input.lengthMillimetres},
                                                     {"usableWidth", input.widthMillimetres},
                                                     {"insideHeight", input.heightMillimetres}};
    Hundredths* targets[] = {&profile.usableLength, &profile.usableWidth, &profile.insideHeight};
    for (size_t index = 0; index < 3; ++index) {
        const Parsed<MetricConversion> converted = fromMillimetres(dimensions[index].second, RoundingRule::TowardCapacity);
        if (!converted.ok()) {
            return Parsed<TrailerProfile>::failure(dimensions[index].first, converted.error->text, converted.error->reason);
        }
        *targets[index] = converted.value->inches;
        profile.conversions.push_back(RecordedConversion{dimensions[index].first, *converted.value});
    }
    return validatedTrailerProfile(std::move(profile));
}

}  // namespace ob::m6
