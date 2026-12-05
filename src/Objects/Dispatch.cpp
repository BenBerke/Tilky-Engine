// The out-of-line members of Dispatch (see Event.hpp and Event.cpp).
#include "Headers/Objects/Event.hpp"

Dispatch::Dispatch() = default;
Dispatch::~Dispatch() = default;
Dispatch::Dispatch(const Dispatch&) = default;
Dispatch::Dispatch(Dispatch&&) noexcept = default;
Dispatch& Dispatch::operator=(const Dispatch&) = default;
Dispatch& Dispatch::operator=(Dispatch&&) noexcept = default;

bool Dispatch::operator==(const Dispatch&) const = default;

bool Dispatch::IsLine() const noexcept { return CanAttachTo(payload, EventOwnerKind::LINE); }
bool Dispatch::IsSector() const noexcept { return CanAttachTo(payload, EventOwnerKind::SECTOR); }
bool Dispatch::IsEntity() const noexcept { return CanAttachTo(payload, EventOwnerKind::ENTITY); }
bool Dispatch::IsLinedef() const noexcept { return CanAttachTo(payload, EventOwnerKind::LINEDEF); }
bool Dispatch::IsLevel() const noexcept { return CanAttachTo(payload, EventOwnerKind::LEVEL); }
