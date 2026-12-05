#pragma once
// ============================================================================
// m6EvidenceManifest.hpp - MOD-93: the evidence bundle of an acceptance run (EVID-01, NFR-01..03).
//
// Records results; never makes them. A test's status comes only from an execution record whose
// commit, build and fixture match this manifest: anything else stays NOT_RUN or BLOCKED, and a
// mismatched record is kept with its own identity and marked ineligible. A dirty working tree can
// never be acceptance evidence. Times are recorded and never judged (the 10-second target is M8).
// ============================================================================

#include "m6Canonical.hpp"
#include "m6DefaultParameter.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

enum class EvidenceStatus { Pass, Fail, Blocked, NotRun };

struct BuildIdentity {
    std::string commit;  // full hash
    bool clean;
    std::string platform;
    std::string compiler;
    std::string buildId;
};

struct FileHash {
    std::string path;
    std::string sha256;
};

// What a measured time covers. Recorded as given; M6 sets no threshold on it (the end-to-end
// target is M8).
struct TimingRecord {
    std::string boundary;  // what was timed, start to end
    std::string workload;
    std::size_t workers;
    std::int64_t durationMilliseconds;
    std::string context;   // e.g. the machine the figure came from
};

struct ExecutionRecord {
    std::string testId;
    std::string commit;
    std::string buildId;
    std::string fixtureKey;
    bool passed;
};

struct EvidenceEntry {
    std::string testId;
    std::string fixtureKey;
    EvidenceStatus status = EvidenceStatus::NotRun;
    std::string blocker;                       // why BLOCKED
    std::vector<ExecutionRecord> ineligible;   // records kept but not counted
};

class EvidenceManifest {
public:
    explicit EvidenceManifest(BuildIdentity build) : build_(std::move(build)) {}

    void addInput(FileHash file) { inputs_.push_back(std::move(file)); }
    void addOutput(FileHash file) { outputs_.push_back(std::move(file)); }
    void setProductMasterHash(std::string hash) { productMasterHash_ = std::move(hash); }
    void setConfiguration(std::string fingerprint) { configuration_ = std::move(fingerprint); }
    void setDefaultParameter(DefaultParameterRecord record) { defaultParameter_ = std::move(record); }
    void addCommand(std::string command) { commands_.push_back(std::move(command)); }
    void setTimes(std::string start, std::string end) { start_ = std::move(start), end_ = std::move(end); }
    void addTiming(TimingRecord timing) { timings_.push_back(std::move(timing)); }

    // Every test starts NOT_RUN.
    void expect(const std::string& testId, const std::string& fixtureKey);
    // A fixture that is not present: the test is BLOCKED with the reason, never passed.
    void blockMissingFixture(const std::string& testId, const std::string& reason);
    // Applies a record only when it names this build's commit and build and the entry's fixture.
    void record(const ExecutionRecord& execution);

    bool acceptanceEligible() const { return build_.clean; }
    const std::map<std::string, EvidenceEntry>& entries() const { return entries_; }
    CanonicalValue value() const;

private:
    BuildIdentity build_;
    std::vector<FileHash> inputs_;
    std::vector<FileHash> outputs_;
    std::string productMasterHash_;
    std::string configuration_;
    DefaultParameterRecord defaultParameter_ = recordDefaultParameter(std::nullopt);
    std::vector<std::string> commands_;
    std::string start_;
    std::string end_;
    std::vector<TimingRecord> timings_;
    std::map<std::string, EvidenceEntry> entries_;
};

const char* evidenceStatusName(EvidenceStatus status);

}  // namespace ob::m6
