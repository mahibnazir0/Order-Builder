#include "m6Boundary.hpp"

using namespace std;

namespace ob::m6 {

bool fitsWithin(Hundredths used, Hundredths limit, LimitEquality rule) {
    switch (rule) {
        case LimitEquality::Accept: return used <= limit;
    }
    return false;
}

optional<Hundredths> checkedSum(Hundredths left, Hundredths right) {
    const optional<int64_t> sum = checkedAdd(left.count(), right.count());
    if (!sum) return nullopt;
    return Hundredths(*sum);
}

bool strictlyBelow(Hundredths stackHeight, Hundredths insideHeight) { return stackHeight < insideHeight; }

}  // namespace ob::m6
