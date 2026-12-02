from datetime import UTC, datetime, timedelta

import pytest

from fermon.fermentation.application import IngestReading, IngestReadingCommand, IngestResult
from fermon.fermentation.domain import InvalidReadingError, MeasurementType, Reading
from tests.fermentation.fakes import InMemoryReadingRepository, InMemoryTankRepository

NOW = datetime(2026, 1, 1, 12, 0, tzinfo=UTC)


def make_command(**overrides: object) -> IngestReadingCommand:
    fields: dict[str, object] = {
        "tank_id": "tank-1",
        "sensor_id": "sensor-1",
        "measurement": "temperature",
        "value": 18.5,
        "unit": "celsius",
        "recorded_at": NOW,
    }
    fields.update(overrides)
    return IngestReadingCommand(**fields)  # type: ignore[arg-type]


async def test_ingest_stores_and_returns_reading() -> None:
    repo = InMemoryReadingRepository()

    result = await IngestReading(repo, InMemoryTankRepository()).execute(make_command())

    expected = Reading("tank-1", "sensor-1", MeasurementType.TEMPERATURE, 18.5, "celsius", NOW)
    assert result == IngestResult(reading=expected, created=True)
    assert repo.readings == [expected]


async def test_duplicate_returns_the_stored_reading_not_the_new_value() -> None:
    repo = InMemoryReadingRepository()
    use_case = IngestReading(repo, InMemoryTankRepository())
    await use_case.execute(make_command(value=18.5))

    result = await use_case.execute(make_command(value=19.0))

    assert result.created is False
    assert result.reading.value == 18.5
    assert [r.value for r in repo.readings] == [18.5]


async def test_unknown_measurement_raises_and_stores_nothing() -> None:
    repo = InMemoryReadingRepository()

    with pytest.raises(InvalidReadingError) as exc:
        await IngestReading(repo, InMemoryTankRepository()).execute(
            make_command(measurement="humidity")
        )

    assert exc.value.field == "measurement"
    assert repo.readings == []


async def test_domain_invalid_value_raises_and_stores_nothing() -> None:
    repo = InMemoryReadingRepository()

    with pytest.raises(InvalidReadingError) as exc:
        await IngestReading(repo, InMemoryTankRepository()).execute(make_command(value=500.0))

    assert exc.value.field == "value"
    assert repo.readings == []


async def test_ingest_registers_the_tank_at_the_first_reading_time() -> None:
    repo, tanks = InMemoryReadingRepository(), InMemoryTankRepository()
    use_case = IngestReading(repo, tanks)

    await use_case.execute(make_command(recorded_at=NOW))
    await use_case.execute(make_command(recorded_at=NOW.replace(hour=13), value=19.0))

    [tank] = await tanks.list()
    assert (tank.id, tank.display_name, tank.first_seen_at) == ("tank-1", None, NOW)


async def test_duplicate_reading_keeps_the_tank_registered_once() -> None:
    repo, tanks = InMemoryReadingRepository(), InMemoryTankRepository()
    use_case = IngestReading(repo, tanks)

    await use_case.execute(make_command())
    await use_case.execute(make_command())

    assert [t.id for t in await tanks.list()] == ["tank-1"]


async def test_invalid_reading_does_not_register_a_tank() -> None:
    repo, tanks = InMemoryReadingRepository(), InMemoryTankRepository()

    with pytest.raises(InvalidReadingError):
        await IngestReading(repo, tanks).execute(make_command(value=500.0))

    assert await tanks.list() == []


async def test_tank_is_registered_before_the_reading_is_stored() -> None:
    order: list[str] = []

    class Spy(InMemoryReadingRepository):
        async def add(self, reading: Reading) -> bool:
            order.append("reading")
            return await super().add(reading)

    class SpyTanks(InMemoryTankRepository):
        async def ensure(self, tank_id: str, seen_at: datetime) -> None:
            order.append("tank")
            await super().ensure(tank_id, seen_at)

    await IngestReading(Spy(), SpyTanks()).execute(make_command())

    assert order == ["tank", "reading"]


async def test_hook_runs_after_a_reading_is_created_but_not_for_duplicates() -> None:
    seen: list[Reading] = []

    async def hook(reading: Reading) -> None:
        seen.append(reading)

    use_case = IngestReading(
        InMemoryReadingRepository(), InMemoryTankRepository(), after_created=hook
    )
    first = await use_case.execute(make_command())
    await use_case.execute(make_command())

    assert seen == [first.reading]


async def test_a_failing_hook_never_fails_the_ingest(caplog: pytest.LogCaptureFixture) -> None:
    async def broken(reading: Reading) -> None:
        raise RuntimeError("alerts are down")

    repo = InMemoryReadingRepository()
    with caplog.at_level("ERROR"):
        result = await IngestReading(repo, InMemoryTankRepository(), after_created=broken).execute(
            make_command()
        )

    assert result.created is True and len(repo.readings) == 1
    assert "after-ingest hook failed" in caplog.text


async def test_the_hook_sees_the_reading_already_stored() -> None:
    repo = InMemoryReadingRepository()
    stored_counts: list[int] = []

    async def hook(reading: Reading) -> None:
        stored_counts.append(len(repo.readings))

    await IngestReading(repo, InMemoryTankRepository(), after_created=hook).execute(make_command())

    assert stored_counts == [1]


async def test_a_reading_from_the_future_is_rejected_and_nothing_is_stored() -> None:
    repo, tanks = InMemoryReadingRepository(), InMemoryTankRepository()
    use_case = IngestReading(repo, tanks, clock=lambda: NOW)

    with pytest.raises(InvalidReadingError) as exc:
        await use_case.execute(make_command(recorded_at=NOW + timedelta(hours=1)))

    assert exc.value.field == "recorded_at"
    assert repo.readings == []
    assert await tanks.list() == []


async def test_a_reading_from_an_unsynced_device_clock_is_rejected() -> None:
    repo, tanks = InMemoryReadingRepository(), InMemoryTankRepository()
    use_case = IngestReading(repo, tanks, clock=lambda: NOW)

    with pytest.raises(InvalidReadingError) as exc:
        await use_case.execute(make_command(recorded_at=datetime(1970, 1, 1, tzinfo=UTC)))

    assert exc.value.field == "recorded_at"
    assert repo.readings == []
    assert await tanks.list() == []


async def test_a_late_buffered_reading_is_accepted() -> None:
    repo = InMemoryReadingRepository()
    use_case = IngestReading(repo, InMemoryTankRepository(), clock=lambda: NOW)

    result = await use_case.execute(make_command(recorded_at=NOW - timedelta(days=2)))

    assert result.created is True


async def test_the_default_clock_is_the_real_utc_time() -> None:
    # No clock injected: a reading one day ahead of the real time must be rejected.
    with pytest.raises(InvalidReadingError):
        await IngestReading(InMemoryReadingRepository(), InMemoryTankRepository()).execute(
            make_command(recorded_at=datetime.now(UTC) + timedelta(days=1))
        )
