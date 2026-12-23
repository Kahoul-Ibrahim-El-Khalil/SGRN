from pydantic_settings import BaseSettings, SettingsConfigDict
from pathlib import Path


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_prefix="SGRN_PLATFORM_", env_file=".env", extra="ignore")
    host: str = "127.0.0.1"
    port: int = 8098
    datastore_url: str = "http://127.0.0.1:5000"
    datastore_service: str = "SGRN-datastore.service"
    gateway_url: str = "http://127.0.0.1:8000"
    gateway_service: str = "SGRN-gateway.service"
    prompt_service: str = "SGRN-prompt.service"
    semantic_service: str = "SGRN-semantic-index.service"
    semantic_timer: str = "SGRN-semantic-index.timer"
    gateway_config_path: str = ""
    gateway_config_dir: str = ""
    sclc_path: str = "sclc"
    prompt_url: str = "http://127.0.0.1:8099"
    ollama_url: str = "http://127.0.0.1:11434"
    data_dir: str = str(Path.home() / ".sgrn")
    semantic_enabled_file: str = ""
    dashboard_dir: str = "dashboard"
    timeout_s: float = 3.0

    @property
    def resolved_gateway_config_path(self) -> Path:
        if self.gateway_config_path:
            return Path(self.gateway_config_path).expanduser().resolve()
        return (Path(self.data_dir).expanduser() / "gateway" / "gateway.json").resolve()

    @property
    def resolved_gateway_config_dir(self) -> Path:
        if self.gateway_config_dir:
            return Path(self.gateway_config_dir).expanduser().resolve()
        return self.resolved_gateway_config_path.parent
