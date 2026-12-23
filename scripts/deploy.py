import os
import shutil
import tempfile
import subprocess
import sys
from pathlib import Path
from scripts.common import (
    run, fwd, getCurrentUser, getCurrentHome
)
from scripts.config import (
    TEMPLATE_USER, TEMPLATE_HOME, SGRN_CONFIG_FILES, POSTGRES_CONFIG_FILES,
    SGRN_USER_HOME, CONFIG_DIR, PG_DATA_DIR, POSTGRES_CONFIG_DIR, NGINX_CONFIG_DIR,
    SYSTEMD_CONFIG_DIR, BUILD_DIR_NAME, DESERTATION_FOLDERS,
    BACKEND_DIR
)

def syncConfigs(root: Path, conda_prefix: str):
    print("\n[Sync] Syncing configurations...")
    user, home = getCurrentUser(), getCurrentHome()
    sgrn_home = SGRN_USER_HOME
    sgrn_home.mkdir(parents=True, exist_ok=True)

    def dynamicCopy(src: Path, dst: Path):
        content = src.read_text().replace(TEMPLATE_HOME, home).replace(TEMPLATE_USER, user)
        dst.write_text(content)

    for f in SGRN_CONFIG_FILES:
        src = CONFIG_DIR / f
        if src.exists(): dynamicCopy(src, sgrn_home / f)
    
    pg_data = PG_DATA_DIR
    if pg_data.exists():
        pg_src = POSTGRES_CONFIG_DIR
        for f in POSTGRES_CONFIG_FILES:
            src = pg_src / f
            if src.exists(): dynamicCopy(src, pg_data / f)

    if conda_prefix:
        nginx_dst = Path(conda_prefix) / "etc" / "nginx"
        nginx_dst.mkdir(parents=True, exist_ok=True)
        src_nginx = NGINX_CONFIG_DIR
        if src_nginx.exists():
            for item in src_nginx.rglob("*"):
                if item.is_file():
                    target = nginx_dst / item.relative_to(src_nginx)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    dynamicCopy(item, target)

def deploySystemd(root: Path):
    print("[Systemd] Deploying Systemd services...")
    src_dir = SYSTEMD_CONFIG_DIR
    dst_dir = Path("/etc/systemd/system")
    user, home = getCurrentUser(), getCurrentHome()
    if not src_dir.exists(): return

    with tempfile.TemporaryDirectory() as tmp_dir:
        tmp_path = Path(tmp_dir)
        data_dir = Path.home() / ".local" / "share" / "sgrn"
        for svc in [*src_dir.glob("*.service"), *src_dir.glob("*.timer")]:
            content = (svc.read_text()
                       .replace(f"User={TEMPLATE_USER}", f"User={user}")
                       .replace(f"Group={TEMPLATE_USER}", f"Group={user}")
                       .replace(TEMPLATE_HOME, home)
                       .replace("${SGRN_USER}", user)
                       .replace("${SGRN_DATA_DIR}", str(data_dir)))
            processed_svc = tmp_path / svc.name; processed_svc.write_text(content)
            run(["sudo", "cp", str(processed_svc), str(dst_dir / svc.name)], label=f"deploy {svc.name}")
    run(["sudo", "systemctl", "daemon-reload"], label="daemon-reload")

def deployPrompt(root: Path, data_dir: Path | None = None):
    """Install the optional prompt runtime and its Python-served dashboard.

    The prompt process is deliberately not a dependency of datastore. This
    helper is part of the platform deployment flow, while the prompt unit can
    still be omitted with ``--no-prompt`` or managed independently.
    """
    data_dir = data_dir or (Path.home() / ".local" / "share" / "sgrn")
    install = root / "scripts" / "install_prompt.py"
    install_dashboard = root / "scripts" / "install_prompt_dashboard.py"
    if not install.exists() or not install_dashboard.exists():
        raise FileNotFoundError("prompt installation scripts are missing")

    run([sys.executable, str(install), "--data-dir", str(data_dir)], label="install prompt runtime")
    run([sys.executable, str(install_dashboard), "--data-dir", str(data_dir)], label="install prompt dashboard")

    # The datastore's embedded config generator is the authoritative systemd
    # installer. For this legacy deployment helper, install the same unit so
    # both deployment paths produce the same service set.
    unit = root / "sgrn" / "lib" / "datastore" / "configs" / "systemd" / "SGRN-prompt.service"
    if unit.exists():
        user, home = getCurrentUser(), getCurrentHome()
        content = unit.read_text().replace("${SGRN_USER}", user).replace("${SGRN_USER_HOME}", home).replace("${SGRN_DATA_DIR}", str(data_dir))
        with tempfile.TemporaryDirectory() as tmp_dir:
            staged = Path(tmp_dir) / unit.name
            staged.write_text(content)
            run(["sudo", "cp", str(staged), "/etc/systemd/system/" + unit.name], label="deploy SGRN-prompt.service")
        run(["sudo", "systemctl", "daemon-reload"], label="daemon-reload")
        run(["sudo", "systemctl", "enable", "--now", unit.name], label="enable SGRN-prompt.service")

def deployPlatform(root: Path, data_dir: Path | None = None):
    data_dir = data_dir or (Path.home() / ".local" / "share" / "sgrn")
    run([sys.executable, str(root / "scripts" / "install_platform.py"), "--data-dir", str(data_dir)], label="install platform runtime")
    run([sys.executable, str(root / "scripts" / "install_platform_dashboard.py"), "--data-dir", str(data_dir)], label="install platform dashboard")
    deployPrompt(root, data_dir)
    run([sys.executable, str(root / "scripts" / "install_semantic_indexer.py"), "--data-dir", str(data_dir)], label="install semantic indexer")
    run([sys.executable, str(root / "scripts" / "provision_models.py"), "--data-dir", str(data_dir)], label="provision runtime models")
    unit = root / "sgrn/lib/datastore/configs/systemd/SGRN-platform.service"
    user, home = getCurrentUser(), getCurrentHome()
    content = unit.read_text().replace("${SGRN_USER}", user).replace("${SGRN_USER_HOME}", home).replace("${SGRN_DATA_DIR}", str(data_dir))
    with tempfile.TemporaryDirectory() as tmp_dir:
        staged = Path(tmp_dir) / unit.name; staged.write_text(content)
        run(["sudo", "cp", str(staged), "/etc/systemd/system/" + unit.name], label="deploy SGRN-platform.service")
    control_unit = root / "sgrn/lib/datastore/configs/systemd/SGRN-platform-control.service"
    if control_unit.exists():
        control_content = (control_unit.read_text()
                           .replace("${SGRN_USER}", user)
                           .replace("${SGRN_USER_HOME}", home)
                           .replace("${SGRN_DATA_DIR}", str(data_dir)))
        with tempfile.TemporaryDirectory() as tmp_dir:
            staged = Path(tmp_dir) / control_unit.name; staged.write_text(control_content)
            run(["sudo", "cp", str(staged), "/etc/systemd/system/" + control_unit.name], label="deploy SGRN-platform-control.service")
    # Install the gateway supervisor alongside the platform control plane. The
    # unit is conditional on a gateway.json, so platform-only deployments stay
    # healthy until an operator provisions a gateway profile.
    gateway_unit = root / "sgrn/lib/datastore/configs/systemd/SGRN-gateway.service"
    if gateway_unit.exists():
        gateway_content = (gateway_unit.read_text()
                           .replace("${SGRN_USER}", user)
                           .replace("${SGRN_USER_HOME}", home)
                           .replace("${SGRN_DATA_DIR}", str(data_dir)))
        with tempfile.TemporaryDirectory() as tmp_dir:
            staged = Path(tmp_dir) / gateway_unit.name; staged.write_text(gateway_content)
            run(["sudo", "cp", str(staged), "/etc/systemd/system/" + gateway_unit.name], label="deploy SGRN-gateway.service")
    sudoers = root / "sgrn/lib/datastore/configs/sudoers.d/SGRN-platform"
    if sudoers.exists():
        content = sudoers.read_text().replace("__SGRN_USER__", user)
        with tempfile.TemporaryDirectory() as tmp_dir:
            staged = Path(tmp_dir) / sudoers.name
            staged.write_text(content)
            staged.chmod(0o440)
            run(["sudo", "cp", str(staged), "/etc/sudoers.d/" + sudoers.name], label="deploy SGRN platform service policy")
    run(["sudo", "systemctl", "daemon-reload"], label="daemon-reload")
    run(["sudo", "systemctl", "enable", "--now", unit.name], label="enable SGRN-platform.service")
    semantic_timer = root / "sgrn/lib/datastore/configs/systemd/SGRN-semantic-index.timer"
    semantic_service = root / "sgrn/lib/datastore/configs/systemd/SGRN-semantic-index.service"
    if semantic_timer.exists() and semantic_service.exists():
        user = getCurrentUser()
        with tempfile.TemporaryDirectory() as tmp_dir:
            for source in (semantic_service, semantic_timer):
                staged = Path(tmp_dir) / source.name
                staged.write_text(source.read_text().replace("${SGRN_USER}", user).replace("${SGRN_DATA_DIR}", str(data_dir)))
                run(["sudo", "cp", str(staged), "/etc/systemd/system/" + staged.name], label=f"deploy {source.name}")
        run(["sudo", "systemctl", "daemon-reload"], label="reload semantic timer")
        run(["sudo", "systemctl", "enable", "--now", semantic_timer.name], label="enable semantic timer")

def ensureGarage(root: Path) -> bool:
    """Check the prebuilt `garage` binary is on PATH (https://garagehq.deuxfleurs.fr,
    or `cargo install`). Unlike MinIO there is nothing to compile here."""
    print("[Garage] Checking for garage binary...")
    garage = shutil.which("garage")
    if garage:
        return True
    # shutil.which() silently skips non-executable files. A freshly downloaded
    # release often lands without the executable bit, and then `env garage`
    # exits with status 126 while systemd only surfaces a SIGTERM loop on the
    # dependent datastore unit. Find it anyway and fix the mode.
    for directory in os.environ.get("PATH", "").split(os.pathsep):
        candidate = Path(directory) / "garage"
        if candidate.is_file():
            print(f"[Garage] WARNING: {candidate} is not executable; setting +x.")
            candidate.chmod(candidate.stat().st_mode | 0o111)
            return True
    print("[Garage] ERROR: `garage` not found on PATH. Install the prebuilt")
    print("  binary (~/bin or /usr/local/bin) then provision once per machine:")
    print("  garage -c $SGRN_DATA_DIR/garage/garage.toml layout assign -z dc1 -c 50G <node-id>")
    print("  garage -c $SGRN_DATA_DIR/garage/garage.toml layout apply --version 1")
    print("  garage -c $SGRN_DATA_DIR/garage/garage.toml key import $GARAGE_ACCESS_KEY $GARAGE_SECRET_KEY -n sgrn-datastore --yes")
    print("  garage -c $SGRN_DATA_DIR/garage/garage.toml bucket create sgrn-uploads")
    print("  garage -c $SGRN_DATA_DIR/garage/garage.toml bucket allow --read --write sgrn-uploads --key sgrn-datastore")
    return False

def syncDesertations(root: Path, targets: list[str] = None):
    print("[Desers] Building Desertations...")
    ds = root / "desertation" / "build.py"
    cmd = [sys.executable, str(ds)]
    if targets:
        cmd.extend(targets)
    if ds.exists(): subprocess.run(cmd, check=True)
    dst = root / BUILD_DIR_NAME / "desertations"
    dst.mkdir(parents=True, exist_ok=True)
    for p in DESERTATION_FOLDERS:
        pdf = root / "desertation" / p / "build" / "main.pdf"
        if pdf.exists(): shutil.copy2(pdf, dst / f"{p.replace(' ', '_')}.pdf")
