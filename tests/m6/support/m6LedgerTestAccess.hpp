#pragma once
// Test-only access to the run ledger's private state (UT-70-08). Defined here and nowhere in src/,
// so no production build carries it.

#include "m6RunLedger.hpp"

namespace ob::m6 {

class RunLedgerTestAccess {
public:
    static void setHeldTotal(RunLedger& ledger, const SourceKey& key, const ExactQty& value) {
        ledger.entries_.at(key).heldTotal = value;
    }
    static void setFirstHoldQuantity(RunLedger& ledger, const SourceKey& key, const ExactQty& value) {
        ledger.entries_.at(key).holds.front().quantity = value;
    }
};

}  // namespace ob::m6
