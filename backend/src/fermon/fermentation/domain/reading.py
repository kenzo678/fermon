import math
from dataclasses import dataclass
from datetime import UTC, datetime, timedelta

from fermon.fermentation.domain.errors import InvalidIdentifierError, InvalidReadingError
from fermon.fermentation.domain.identifier import normalize_id
from fermon.fermentation.domain.measurement import MeasurementType

EARLIEST_RECORDED_AT = datetime(2025, 1, 1, tzinfo=UTC)
"""No real reading predates this system. Earlier times come from a device clock that was never
set: an ESP32 without NTP starts at 1970-01-01, a DS3231 RTC that lost its battery at 2000-01-01."""

MAX_CLOCK_SKEW = timedelta(minutes=5)
"""How far ahead of the server a device clock may run before its readings count as future."""


def check_recorded_at(recorded_at: datetime, now: datetime) -> None:
    """Reject a ``recorded_at`` no sensor could have produced at ``now``.

    Too far in the future (beyond ``MAX_CLOCK_SKEW``) or before ``EARLIEST_RECORDED_AT``. Any past
    time after that floor is accepted: devices buffer readings during outages and send them late.
    Kept out of ``Reading`` itself because it depends on the current time, and stored readings
    must stay loadable whatever the clock says.
    """
    if recorded_at > now + MAX_CLOCK_SKEW:
        raise InvalidReadingError(
            "recorded_at",
            f"{recorded_at.isoformat()} is in the future (more than "
            f"{int(MAX_CLOCK_SKEW.total_seconds())} s ahead of the server); check the device clock",
        )
    if recorded_at < EARLIEST_RECORDED_AT:
        raise InvalidReadingError(
            "recorded_at",
            f"{recorded_at.isoformat()} is before {EARLIEST_RECORDED_AT.date().isoformat()}; "
            "the device clock is probably not set (NTP or RTC)",
        )


@dataclass(frozen=True, slots=True)
class Reading:
    tank_id: str
    sensor_id: str
    measurement: MeasurementType
    value: float
    unit: str
    recorded_at: datetime

    def __post_init__(self) -> None:
        for field in ("tank_id", "sensor_id"):
            try:
                cleaned = normalize_id(field, getattr(self, field))
            except InvalidIdentifierError as error:
                raise InvalidReadingError(error.field, error.reason) from None
            object.__setattr__(self, field, cleaned)

        if not isinstance(self.measurement, MeasurementType):
            raise InvalidReadingError("measurement", "must be a MeasurementType")
        if isinstance(self.value, bool) or not isinstance(self.value, int | float):
            raise InvalidReadingError("value", "must be a real number")
        if not math.isfinite(self.value):
            raise InvalidReadingError("value", "must be a finite number")
        low, high = self.measurement.limits
        if not low <= self.value <= high:
            raise InvalidReadingError(
                "value", f"{self.value} is outside {low}..{high} for {self.measurement.value}"
            )
        if self.unit != self.measurement.unit:
            raise InvalidReadingError(
                "unit", f"expected '{self.measurement.unit}' for {self.measurement.value}"
            )
        if not isinstance(self.recorded_at, datetime):
            raise InvalidReadingError("recorded_at", "must be a datetime")
        if self.recorded_at.tzinfo is None or self.recorded_at.utcoffset() is None:
            raise InvalidReadingError("recorded_at", "must be timezone-aware")
