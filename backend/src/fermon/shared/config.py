import json
import os
from pathlib import Path
from typing import Annotated, Self

from pydantic import Field, SecretStr, field_validator, model_validator
from pydantic_settings import BaseSettings, NoDecode

_FORBIDDEN_PREFIX_CHARS = ("+", "#", "/")

# config.py -> shared -> fermon -> src -> backend (source-tree layout)
DEFAULT_ALEMBIC_INI_PATH = Path(__file__).resolve().parents[3] / "alembic.ini"


class Settings(BaseSettings):
    database_url: str = "postgresql+asyncpg://fermon:fermon@timescaledb:5432/fermon"
    mqtt_host: str = "mosquitto"
    mqtt_port: int = 1883
    mqtt_client_id: str = "fermon-ingestor"
    mqtt_topic_prefix: str = "fermon"
    mqtt_clean_session: bool = False
    # Broker credentials (MQTT_USERNAME / MQTT_PASSWORD). None connects anonymously, which the
    # Compose broker refuses: see mosquitto/ and the README.
    mqtt_username: str | None = None
    mqtt_password: SecretStr | None = None
    # Alert rules (seconds, > 0); see the README. Small values let e2e/smoke runs see alerts fast.
    alert_out_of_range_seconds: int = Field(default=300, gt=0)
    alert_resolve_seconds: int = Field(default=120, gt=0)
    alert_silent_seconds: int = Field(default=600, gt=0)
    alert_silent_check_interval_seconds: int = Field(default=60, gt=0)
    # Server-side login sessions (see the README): lifetime in seconds, and the cookie's Secure
    # flag, off by default so local development over plain http works.
    session_ttl_seconds: int = Field(default=8 * 3600, gt=0)
    session_cookie_secure: bool = False
    # Failed-login throttling (per process): failures allowed per account / per client IP inside
    # the sliding window before login answers 429 (see the README).
    login_max_failures_per_account: int = Field(default=5, gt=0)
    login_max_failures_per_ip: int = Field(default=20, gt=0)
    login_throttle_window_seconds: int = Field(default=15 * 60, gt=0)
    # Batch reports: a silence between two readings longer than this is not counted as in range.
    report_max_gap_seconds: int = Field(default=600, gt=0)
    # Where the ingestor finds Alembic's config; override when not running from the source tree.
    alembic_ini_path: Path = DEFAULT_ALEMBIC_INI_PATH
    # Origins allowed to call the API from a browser. NoDecode: the env value is a plain
    # comma-separated list (or a JSON array), parsed by the validator below.
    cors_origins: Annotated[list[str], NoDecode] = [
        "http://localhost:5173",
        "http://localhost:3000",
    ]

    # Keys accepted in the ``X-Device-Key`` header of ``POST /readings`` (comma-separated).
    # Empty by default: HTTP ingestion is then disabled (MQTT is unaffected).
    device_api_keys: Annotated[list[str], NoDecode] = []

    @field_validator("cors_origins", "device_api_keys", mode="before")
    @classmethod
    def _parse_comma_separated_list(cls, value: object) -> object:
        if isinstance(value, str):
            text = value.strip()
            if text.startswith("["):
                return json.loads(text)
            return [item.strip() for item in text.split(",") if item.strip()]
        return value

    @field_validator("cors_origins")
    @classmethod
    def _reject_wildcard_origin(cls, origins: list[str]) -> list[str]:
        # The API answers with credentials (the session cookie), which browsers refuse to
        # combine with a wildcard origin: list the exact origins instead.
        if "*" in origins:
            raise ValueError("CORS_ORIGINS must list explicit origins; '*' is not allowed")
        return origins

    @model_validator(mode="before")
    @classmethod
    def _reject_mqtt_topic_env(cls, data: object) -> object:
        # ``mqtt_topic`` is derived from the prefix, so a configured MQTT_TOPIC would otherwise
        # be ignored silently (pydantic-settings only reads env vars that match a field).
        if any(name.upper() == "MQTT_TOPIC" for name in os.environ):
            raise ValueError("MQTT_TOPIC is not supported; set MQTT_TOPIC_PREFIX instead")
        return data

    @model_validator(mode="after")
    def _validate_topic_prefix(self) -> Self:
        prefix = self.mqtt_topic_prefix
        if (
            not prefix
            or prefix != prefix.strip()
            or any(char in prefix for char in _FORBIDDEN_PREFIX_CHARS)
        ):
            raise ValueError(
                "MQTT_TOPIC_PREFIX must be a single non-empty topic level without "
                "'+', '#', '/' or surrounding whitespace"
            )
        return self

    @property
    def mqtt_topic(self) -> str:
        return f"{self.mqtt_topic_prefix}/tanks/+/readings"
