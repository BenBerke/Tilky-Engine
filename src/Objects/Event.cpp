// The out-of-line members of Event (see Event.hpp): the variant code for its
// ~45 payload types is generated here once instead of in every file that
// copies or compares an event. Dispatch's are in Dispatch.cpp, so the two
// compile in parallel.
#include "Headers/Objects/Event.hpp"

Event::Event() = default;
Event::~Event() = default;
Event::Event(const Event&) = default;
Event::Event(Event&&) noexcept = default;
Event& Event::operator=(const Event&) = default;
Event& Event::operator=(Event&&) noexcept = default;

bool Event::operator==(const Event& other) const {
    return payload == other.payload && useTag == other.useTag && tagId == other.tagId && calls == other.calls &&
           condition == other.condition && maxTriggers == other.maxTriggers && chance == other.chance;
}

bool Event::IsLine() const noexcept { return CanAttachTo(payload, EventOwnerKind::LINE); }
bool Event::IsSector() const noexcept { return CanAttachTo(payload, EventOwnerKind::SECTOR); }
bool Event::IsEntity() const noexcept { return CanAttachTo(payload, EventOwnerKind::ENTITY); }
bool Event::IsLinedef() const noexcept { return CanAttachTo(payload, EventOwnerKind::LINEDEF); }
bool Event::IsLevel() const noexcept { return CanAttachTo(payload, EventOwnerKind::LEVEL); }
