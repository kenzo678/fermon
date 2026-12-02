from datetime import UTC, datetime, timedelta, timezone

import pytest

from fermon.fermentation.domain import (
    EARLIEST_RECORDED_AT,
    MAX_CLOCK_SKEW,
    InvalidReadingError,
    check_recorded_at,
)

NOW = datetime(2026, 12, 1, 12, 0, tzinfo=UTC)


@pytest.mark.parametrize(
    "recorded_at",
    [
        NOW,
        NOW - timedelta(days=30),  # a reading buffered by the device for a long outage
        NOW + MAX_CLOCK_SKEW,  # device clock slightly ahead of the server
        EARLIEST_RECORDED_AT,
        NOW.astimezone(timezone(timedelta(hours=-4))),  # other offsets compare as instants
    ],
)
def test_plausible_times_are_accepted(recorded_at: datetime) -> None:
    check_recorded_at(recorded_at, now=NOW)


@pytest.mark.parametrize(
    "recorded_at",
    [
        NOW + MAX_CLOCK_SKEW + timedelta(seconds=1),
        NOW + timedelta(days=365),
    ],
)
def test_times_in_the_future_are_rejected(recorded_at: datetime) -> None:
    with pytest.raises(InvalidReadingError) as exc:
        check_recorded_at(recorded_at, now=NOW)

    assert exc.value.field == "recorded_at"
    assert "future" in exc.value.reason


@pytest.mark.parametrize(
    "recorded_at",
    [
        datetime(1970, 1, 1, tzinfo=UTC),  # ESP32 that never synced NTP (Unix epoch)
        datetime(2000, 1, 1, tzinfo=UTC),  # DS3231 RTC reset to its default date
        EARLIEST_RECORDED_AT - timedelta(microseconds=1),
    ],
)
def test_times_before_the_earliest_plausible_date_are_rejected(recorded_at: datetime) -> None:
    with pytest.raises(InvalidReadingError) as exc:
        check_recorded_at(recorded_at, now=NOW)

    assert exc.value.field == "recorded_at"
    assert "before" in exc.value.reason


def test_the_rule_constants_are_sane() -> None:
    assert EARLIEST_RECORDED_AT.tzinfo is not None
    assert timedelta(0) < MAX_CLOCK_SKEW <= timedelta(minutes=10)
