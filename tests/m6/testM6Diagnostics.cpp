// MOD-03 m6Diagnostics: the closed registry, required fields, deterministic order, no silent drop.
#include "doctest.h"
#include <stdexcept>
#include "m6Diagnostics.hpp"

#include <cstddef>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

Message calendarConflict(const string& lane, int day) {
    return Message{MessageCode::E_CALENDAR_CONFLICT, lane, CalendarDate{2026, 11, day}, {}, {}};
}

vector<Message> sampleMessages(size_t count) {
    vector<Message> messages;
    messages.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        messages.push_back(calendarConflict("L" + to_string(index % 37), 1 + static_cast<int>(index % 28)));
        messages.back().evidence["index"] = to_string(index);
    }
    return messages;
}

vector<Message> sortedFrom(const vector<Message>& messages, size_t capacity, size_t threadCount) {
    MessageLog log(capacity);
    vector<thread> workers;
    for (size_t worker = 0; worker < threadCount; ++worker) {
        workers.emplace_back([&, worker] {
            for (size_t index = worker; index < messages.size(); index += threadCount) log.add(messages[index]);
        });
    }
    for (thread& worker : workers) worker.join();
    return log.sorted();
}

bool sameOrder(const vector<Message>& left, const vector<Message>& right) {
    if (left.size() != right.size()) return false;
    for (size_t index = 0; index < left.size(); ++index) {
        if (messageLess(left[index], right[index]) || messageLess(right[index], left[index])) return false;
    }
    return true;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-03-01: the registry holds every code once, in code order, with its spec 12 severity") {
    const vector<CodeSpec>& registry = messageRegistry();
    REQUIRE(registry.size() == static_cast<size_t>(MessageCode::X_PALLET_ASSIGNMENT_UNKNOWN) + 1);
    set<string> names;
    for (size_t index = 0; index < registry.size(); ++index) {
        CHECK(static_cast<size_t>(registry[index].code) == index);
        CHECK(names.insert(registry[index].name).second);
        CHECK(string(registry[index].effect).size() > 0);
    }
    for (const MessageCode code : {MessageCode::E_CALENDAR_CONFLICT, MessageCode::E_NO_AUTHORIZED_SLOT,
                                   MessageCode::E_CARGO_FORM_UNMAPPED, MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED,
                                   MessageCode::E_STALE_REVISION}) {
        CAPTURE(codeSpec(code).name);
        CHECK(codeSpec(code).severity == Severity::Warning);
    }
    for (const MessageCode code : {MessageCode::W_FUTURE_UNAVAILABLE, MessageCode::W_SEGREGATION,
                                   MessageCode::W_SAME_SITE_MAPPING_ABSENT, MessageCode::W_DEFAULT_EQUIPMENT,
                                   MessageCode::W_CLAIM_CONFLICT_REPLANNED, MessageCode::W_NOT_FULL_NO_GOODS_LEFT}) {
        CAPTURE(codeSpec(code).name);
        CHECK(codeSpec(code).severity == Severity::Info);
    }
    CHECK(codeSpec(MessageCode::E_INPUT_SCHEMA).severity == Severity::Error);
    CHECK(codeSpec(MessageCode::E_UOM_UNSUPPORTED).severity == Severity::Error);
    CHECK(codeSpec(MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED).severity == Severity::Info);
}

TEST_CASE("UT-03-01: the internal codes are marked internal and nothing else is") {
    for (const CodeSpec& spec : messageRegistry()) {
        CAPTURE(spec.name);
        CHECK(spec.internal == (spec.name[0] == 'X'));
    }
}

TEST_CASE("UT-03-02: a code outside the registry cannot be written: MessageCode is a closed, scoped enum") {
    // Compile-time: no integer, string or other value converts into a code, so only a registered
    // enumerator can reach a Message.
    static_assert(is_enum<MessageCode>::value, "MessageCode is an enumeration");
    static_assert(!is_convertible<int, MessageCode>::value, "an integer is not a code");
    static_assert(!is_convertible<MessageCode, int>::value, "the enum is scoped");
    static_assert(!is_constructible<MessageCode, string>::value, "a name is not a code");
    static_assert(!is_convertible<const char*, MessageCode>::value, "a name is not a code");
    CHECK(string(codeSpec(MessageCode::E_INPUT_SCHEMA).name) == "E_INPUT_SCHEMA");
}

TEST_CASE("UT-03-03: a message missing a field its code requires is refused") {
    MessageLog log(10);
    const optional<UnitError> noLane = log.add(Message{MessageCode::E_CALENDAR_CONFLICT, "", CalendarDate{2026, 11, 27}, {}, {}});
    REQUIRE(noLane);
    CHECK(noLane->field == "lane");
    const optional<UnitError> noDate = log.add(Message{MessageCode::E_CALENDAR_CONFLICT, "L1", nullopt, {}, {}});
    REQUIRE(noDate);
    CHECK(noDate->field == "date");
    const optional<UnitError> noRows =
        log.add(Message{MessageCode::E_NO_AUTHORIZED_SLOT, "L1", CalendarDate{2026, 11, 27}, {}, {}});
    REQUIRE(noRows);
    CHECK(noRows->field == "sourceRows");
    CHECK_FALSE(log.add(Message{MessageCode::E_NO_AUTHORIZED_SLOT, "L1", CalendarDate{2026, 11, 27}, {"A-001"}, {}}));
    CHECK(log.sorted().size() == 1);
    CHECK(log.droppedCount() == 0);
}

TEST_CASE("UT-03-04: the same messages from 1 and 8 threads sort to the same order") {
    const vector<Message> messages = sampleMessages(2000);
    const vector<Message> fromOne = sortedFrom(messages, 5000, 1);
    REQUIRE(fromOne.size() == messages.size());
    CHECK(sameOrder(fromOne, sortedFrom(messages, 5000, 8)));
    for (size_t index = 1; index < fromOne.size(); ++index) CHECK_FALSE(messageLess(fromOne[index], fromOne[index - 1]));
}

TEST_CASE("UT-03-05: overflow is counted and reported, never cut silently") {
    const vector<Message> messages = sampleMessages(10000);
    MessageLog log(100);
    size_t refusedForCapacity = 0;
    for (const Message& message : messages) {
        const optional<UnitError> refused = log.add(message);
        if (refused && refused->field == "capacity") ++refusedForCapacity;
    }
    CHECK(log.droppedCount() == 9900);
    CHECK(refusedForCapacity <= 9900);
    const vector<Message> kept = log.sorted();
    REQUIRE(kept.size() == 101);
    size_t overflowMessages = 0;
    for (const Message& message : kept) {
        if (message.code != MessageCode::X_MESSAGE_LOG_OVERFLOW) continue;
        ++overflowMessages;
        CHECK(message.evidence.at("dropped") == "9900");
        CHECK(message.evidence.at("capacity") == "100");
    }
    CHECK(overflowMessages == 1);
}

TEST_CASE("UT-03-05: what an overflowing log keeps does not depend on thread count") {
    const vector<Message> messages = sampleMessages(3000);
    CHECK(sameOrder(sortedFrom(messages, 50, 1), sortedFrom(messages, 50, 8)));
}

TEST_CASE("m6Diagnostics: a log of capacity zero keeps nothing but counts everything") {
    MessageLog log(0);
    CHECK(log.add(calendarConflict("L1", 3))->field == "capacity");
    CHECK(log.droppedCount() == 1);
    const vector<Message> kept = log.sorted();
    REQUIRE(kept.size() == 1);
    CHECK(kept.front().code == MessageCode::X_MESSAGE_LOG_OVERFLOW);
}

TEST_CASE("UT-03-02: an invalid enum cannot index past the message registry") {
    const auto unknown = static_cast<MessageCode>(-1);
    CHECK_THROWS_AS(codeSpec(unknown), std::out_of_range);
    MessageLog log(1);
    const auto error = log.add(Message{unknown, "", nullopt, {}, {}});
    REQUIRE(error);
    CHECK(error->field == "code");
    CHECK(log.sorted().empty());
    CHECK(log.droppedCount() == 0);
}

TEST_CASE("UT-03-05: a full log keeps the earliest sorted entries with any worker count") {
    const vector<Message> messages = {calendarConflict("L2", 1), calendarConflict("L1", 2),
                                      calendarConflict("L1", 1), calendarConflict("L0", 3)};
    const auto exactlyFull = sortedFrom(messages, messages.size(), 1);
    REQUIRE(exactlyFull.size() == messages.size());
    CHECK(exactlyFull.back().lane == "L2");
    for (const size_t workers : {1, 2, 4, 8}) {
        CAPTURE(workers);
        const auto overflow = sortedFrom(messages, 2, workers);
        REQUIRE(overflow.size() == 3);
        CHECK(overflow[0].lane == "L0");
        CHECK(overflow[1].lane == "L1");
        CHECK(overflow[1].date == CalendarDate{2026, 11, 1});
        CHECK(overflow[2].code == MessageCode::X_MESSAGE_LOG_OVERFLOW);
        CHECK(overflow[2].evidence.at("dropped") == "2");
    }
}

}  // TEST_SUITE
