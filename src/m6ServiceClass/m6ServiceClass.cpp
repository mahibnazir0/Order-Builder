#include "m6ServiceClass.hpp"

namespace ob::m6 {

ServiceClass serviceClassFor(CalendarDate due, CalendarDate departure) {
    return departure < due ? ServiceClass::CanGo : ServiceClass::MustGo;
}

}  // namespace ob::m6
