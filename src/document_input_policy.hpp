#pragma once
#include <cstdint>

namespace thief {
// JournalController::UpdateInput (e29410) sends native LX to e22520 in
// page view (9) and page-turn animations (7/8). Other phases inspect items,
// point at entries, or open/close the journal; their prop axes stay reserved.
constexpr bool journalPageInput(bool journal,bool text,bool transition,uint32_t phase){
 return journal&&!text&&!transition&&phase>=7&&phase<=9;
}
}
