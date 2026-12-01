#include "m6EvidenceManifest.hpp"

using namespace std;

namespace ob::m6 {

const char* evidenceStatusName(EvidenceStatus status) {
    switch (status) {
        case EvidenceStatus::Pass: return "PASS";
        case EvidenceStatus::Fail: return "FAIL";
        case EvidenceStatus::Blocked: return "BLOCKED";
        case EvidenceStatus::NotRun: return "NOT_RUN";
    }
    return "NOT_RUN";
}

void EvidenceManifest::expect(const string& testId, const string& fixtureKey) {
    entries_.emplace(testId, EvidenceEntry{testId, fixtureKey, EvidenceStatus::NotRun, "", {}});
}

void EvidenceManifest::blockMissingFixture(const string& testId, const string& reason) {
    EvidenceEntry& entry = entries_[testId];
    entry.testId = testId;
    entry.status = EvidenceStatus::Blocked;
    entry.blocker = reason;
}

void EvidenceManifest::record(const ExecutionRecord& execution) {
    const auto found = entries_.find(execution.testId);
    if (found == entries_.end()) return;
    EvidenceEntry& entry = found->second;
    const bool matches = execution.commit == build_.commit && execution.buildId == build_.buildId && execution.fixtureKey == entry.fixtureKey;
    if (!matches || entry.status == EvidenceStatus::Blocked) {
        entry.ineligible.push_back(execution);
        return;
    }
    entry.status = execution.passed ? EvidenceStatus::Pass : EvidenceStatus::Fail;
}

CanonicalValue EvidenceManifest::value() const {
    const auto files = [](const vector<FileHash>& list) {
        CanonicalValue array = CanonicalValue::sortedArray();
        for (const FileHash& file : list) {
            array.push(CanonicalValue::object().set("path", CanonicalValue::string(file.path)).set("sha256", CanonicalValue::string(file.sha256)));
        }
        return array;
    };
    CanonicalValue commands = CanonicalValue::orderedArray();
    for (const string& command : commands_) commands.push(CanonicalValue::string(command));
    CanonicalValue results = CanonicalValue::sortedArray();
    for (const auto& [testId, entry] : entries_) {
        CanonicalValue ineligible = CanonicalValue::sortedArray();
        for (const ExecutionRecord& record : entry.ineligible) {
            ineligible.push(CanonicalValue::object()
                                .set("commit", CanonicalValue::string(record.commit))
                                .set("build_id", CanonicalValue::string(record.buildId))
                                .set("fixture_key", CanonicalValue::string(record.fixtureKey))
                                .set("passed", CanonicalValue::boolean(record.passed)));
        }
        results.push(CanonicalValue::object()
                         .set("test_id", CanonicalValue::string(testId))
                         .set("fixture_key", CanonicalValue::string(entry.fixtureKey))
                         .set("status", CanonicalValue::string(evidenceStatusName(entry.status)))
                         .set("blocker", CanonicalValue::string(entry.blocker))
                         .set("ineligible_records", std::move(ineligible)));
    }
    CanonicalValue timings = CanonicalValue::orderedArray();
    for (const TimingRecord& timing : timings_) {
        timings.push(CanonicalValue::object()
                         .set("boundary", CanonicalValue::string(timing.boundary))
                         .set("workload", CanonicalValue::string(timing.workload))
                         .set("workers", CanonicalValue::integer(static_cast<int64_t>(timing.workers)))
                         .set("duration_ms", CanonicalValue::integer(timing.durationMilliseconds))
                         .set("context", CanonicalValue::string(timing.context)));
    }
    return CanonicalValue::object()
        .set("schema_version", CanonicalValue::string("M6-EVIDENCE-0.1-PROPOSED"))
        .set("timings", std::move(timings))
        .set("commit", CanonicalValue::string(build_.commit))
        .set("clean", CanonicalValue::boolean(build_.clean))
        .set("acceptance_eligible", CanonicalValue::boolean(acceptanceEligible()))
        .set("platform", CanonicalValue::string(build_.platform))
        .set("compiler", CanonicalValue::string(build_.compiler))
        .set("build_id", CanonicalValue::string(build_.buildId))
        .set("inputs", files(inputs_))
        .set("product_master_sha256", CanonicalValue::string(productMasterHash_))
        .set("configuration", CanonicalValue::string(configuration_))
        .set("default_parameter", defaultParameterValue(defaultParameter_))
        .set("commands", std::move(commands))
        .set("outputs", files(outputs_))
        .set("results", std::move(results))
        .set("start_time", CanonicalValue::string(start_))
        .set("end_time", CanonicalValue::string(end_))
        .set("timing_judged", CanonicalValue::boolean(false));
}

}  // namespace ob::m6
