// UT-44-10: links ob_m6_validator without ob_m6_geometry; a geometry symbol here would not link.
#include "m6LayoutValidator.hpp"

using namespace std;
using namespace ob::m6;

int main() {
    const ValidatorRequest request{{{"A", Hundredths(4000), Hundredths(4800), true}}, Hundredths(10000), Hundredths(10000)};
    const WitnessVerdict verdict =
        validateWitness(request, {{"A", Hundredths(0), Hundredths(0), Hundredths(4000), Hundredths(4800), false}});
    return verdict.accepted ? 0 : 1;
}
