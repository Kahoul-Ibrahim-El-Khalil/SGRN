# Repository actions

Small command line entry points for common maintenance tasks. Run them from the repository root with the SGRN development environment active:

- `python3 actions/db-init.py` initializes the local database.
- `python3 actions/db-reinit.py` removes and recreates the local database data directory.
- `python3 actions/orm-gen.py` regenerates datastore ORM models.
- `python3 actions/web-deploy.py` builds and deploys the web applications.
- `python3 actions/config-sync.py --systemd` deploys the complete systemd
  platform, including the prompt runtime, dashboard, and unified Nginx routes.
- Add `--no-prompt` to deploy only the C++ datastore/gateway stack.
- `python3 scripts/install_prompt.py` creates the prompt-service environment;
  `scripts/install_prompt_dashboard.py` installs its xmake/Bun-built assets.

The reusable implementations remain in `scripts/` (`scripts/db.py`, `scripts/web.py`, and `scripts/deploy.py`).
