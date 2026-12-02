from collections.abc import AsyncIterator
from datetime import UTC, datetime, timedelta

import pytest
import pytest_asyncio
from fastapi import FastAPI
from httpx import ASGITransport, AsyncClient
from sqlalchemy import text
from sqlalchemy.ext.asyncio import AsyncEngine

from fermon.main import create_app
from fermon.shared.config import Settings
from tests.auth_helpers import CSRF_HEADERS, DEVICE_HEADERS, DEVICE_KEY, sign_in_fake_sessions

pytestmark = pytest.mark.integration

BODY = {
    "tank_id": "tank-1",
    "sensor_id": "probe-a",
    "measurement": "temperature",
    "value": 18.5,
    "unit": "celsius",
    "recorded_at": "2026-01-01T10:00:00Z",
}
RANGE = {"start": "2026-01-01T00:00:00Z", "end": "2026-01-02T00:00:00Z"}
# Short enough that two readings spanning it stay within the allowed clock skew (no future times).
OUT_OF_RANGE_SECONDS = 60


@pytest_asyncio.fixture
async def client(engine: AsyncEngine, migrated_database_url: str) -> AsyncIterator[AsyncClient]:
    """Real app (real lifespan, real repository) wired to the test database only."""
    app: FastAPI = create_app(
        Settings(
            database_url=migrated_database_url,
            device_api_keys=[DEVICE_KEY],
            alert_out_of_range_seconds=OUT_OF_RANGE_SECONDS,
        )
    )
    sign_in_fake_sessions(app)
    async with app.router.lifespan_context(app):
        transport = ASGITransport(app=app)
        async with AsyncClient(
            transport=transport,
            base_url="http://test",
            headers={**CSRF_HEADERS, **DEVICE_HEADERS},
        ) as client:
            yield client


async def test_post_then_get_round_trip(client: AsyncClient) -> None:
    created = await client.post("/readings", json=BODY)
    listed = await client.get("/tanks/tank-1/readings", params=RANGE)

    assert created.status_code == 201
    assert listed.status_code == 200
    assert listed.json() == [created.json()]
    assert listed.json()[0]["value"] == 18.5


async def test_duplicate_post_returns_the_first_value_and_keeps_a_single_row(
    client: AsyncClient, engine: AsyncEngine
) -> None:
    first = await client.post("/readings", json=BODY)
    second = await client.post("/readings", json={**BODY, "value": 19.0})

    assert first.status_code == 201
    assert second.status_code == 200
    assert second.json() == first.json()
    assert second.json()["value"] == 18.5
    async with engine.connect() as conn:
        assert await conn.scalar(text("SELECT count(*) FROM readings")) == 1


@pytest.mark.parametrize(
    ("offset_timestamp", "utc_timestamp"),
    [
        ("2026-01-01T12:00:00+02:00", "2026-01-01T10:00:00Z"),
        ("2026-01-01T07:00:00-03:00", "2026-01-01T10:00:00Z"),
    ],
)
async def test_non_utc_offsets_are_answered_normalized_to_utc_in_post_and_get(
    client: AsyncClient, offset_timestamp: str, utc_timestamp: str
) -> None:
    created = await client.post("/readings", json={**BODY, "recorded_at": offset_timestamp})
    listed = await client.get("/tanks/tank-1/readings", params=RANGE)

    assert created.status_code == 201
    assert created.json()["recorded_at"] == utc_timestamp
    assert listed.json() == [created.json()]


async def test_ingest_registers_the_tank_once_and_tanks_endpoints_show_latest_readings(
    client: AsyncClient, engine: AsyncEngine
) -> None:
    await client.post("/readings", json=BODY)
    await client.post(
        "/readings", json={**BODY, "value": 19.0, "recorded_at": "2026-01-01T11:00:00Z"}
    )
    await client.post("/readings", json=BODY)  # duplicate

    listed = await client.get("/tanks")
    single = await client.get("/tanks/tank-1")
    missing = await client.get("/tanks/nope")

    assert listed.status_code == 200
    [tank] = listed.json()
    assert tank["id"] == "tank-1"
    assert tank["first_seen_at"] == "2026-01-01T10:00:00Z"
    assert tank["latest"]["temperature"]["value"] == 19.0
    assert tank["latest"]["pressure"] is None
    assert single.json() == tank
    assert missing.status_code == 404
    async with engine.connect() as conn:
        assert await conn.scalar(text("SELECT count(*) FROM tanks")) == 1


async def test_batch_lifecycle_end_to_end_with_active_batch_in_the_overview(
    client: AsyncClient, engine: AsyncEngine
) -> None:
    await client.post("/readings", json=BODY)
    await client.post("/readings", json={**BODY, "tank_id": "tank-2", "sensor_id": "p2"})
    payload = {"tank_id": "tank-1", "beer_name": "Lager", "style": "Helles", "template": "lager"}

    first = (await client.post("/batches", json=payload)).json()
    second = (await client.post("/batches", json={**payload, "beer_name": "Other"})).json()
    ghost = await client.post("/batches", json={**payload, "tank_id": "ghost"})
    started = await client.post(f"/batches/{first['id']}/start")
    conflict = await client.post(f"/batches/{second['id']}/start")
    overview = (await client.get("/tanks")).json()
    detail = (await client.get("/tanks/tank-1")).json()

    assert first["targets"]["temperature_max"] == 12.0
    assert ghost.status_code == 404
    assert started.status_code == 200 and started.json()["status"] == "active"
    assert conflict.status_code == 409
    assert overview[0]["active_batch"]["id"] == first["id"]
    assert overview[0]["active_batch"]["targets"]["pressure_max"] == 1.2
    assert overview[1]["active_batch"] is None
    assert detail == overview[0]

    await client.post(f"/batches/{first['id']}/finish")
    assert (await client.get("/tanks/tank-1")).json()["active_batch"] is None
    assert (await client.post(f"/batches/{second['id']}/start")).status_code == 200
    async with engine.connect() as conn:
        assert await conn.scalar(text("SELECT count(*) FROM batches WHERE status='active'")) == 1


async def test_post_readings_evaluates_alerts_for_the_active_batch(
    client: AsyncClient, engine: AsyncEngine
) -> None:
    await client.post("/readings", json=BODY)  # registers tank-1
    batch = (
        await client.post(
            "/batches",
            json={
                "tank_id": "tank-1",
                "beer_name": "Lager",
                "style": "Helles",
                "template": "lager",
            },
        )
    ).json()
    await client.post(f"/batches/{batch['id']}/start")
    started = datetime.now(UTC)

    # lager max is 12 degrees; the readings span more than the out-of-range threshold
    for offset in (timedelta(seconds=1), timedelta(seconds=OUT_OF_RANGE_SECONDS + 30)):
        body = {**BODY, "value": 25.0, "recorded_at": (started + offset).isoformat()}
        assert (await client.post("/readings", json=body)).status_code == 201

    async with engine.connect() as conn:
        rows = (
            await conn.execute(text("SELECT kind, measurement, status, batch_id FROM alerts"))
        ).all()
    assert [(r.kind, r.measurement, r.status, str(r.batch_id)) for r in rows] == [
        ("out_of_range", "temperature", "open", batch["id"])
    ]


async def test_finishing_a_batch_resolves_its_unresolved_alerts(
    client: AsyncClient, engine: AsyncEngine
) -> None:
    await client.post("/readings", json=BODY)  # registers tank-1
    batch = (
        await client.post(
            "/batches",
            json={
                "tank_id": "tank-1",
                "beer_name": "Lager",
                "style": "Helles",
                "template": "lager",
            },
        )
    ).json()
    await client.post(f"/batches/{batch['id']}/start")
    started = datetime.now(UTC)
    for offset in (timedelta(seconds=1), timedelta(seconds=OUT_OF_RANGE_SECONDS + 30)):
        body = {**BODY, "value": 25.0, "recorded_at": (started + offset).isoformat()}
        await client.post("/readings", json=body)
    query = text("SELECT status, details->>'resolution' AS resolution FROM alerts")
    async with engine.connect() as conn:
        assert [r.status for r in (await conn.execute(query)).all()] == ["open"]

    assert (await client.post(f"/batches/{batch['id']}/finish")).status_code == 200

    async with engine.connect() as conn:
        rows = (await conn.execute(query)).all()
    assert [(r.status, r.resolution) for r in rows] == [("resolved", "batch_finished")]
