# SGRN Prompt service boundary

The prompt service is an independently deployable integration service. This
library boundary contains its product specification and shared integration
contracts; it does not make the datastore or gateway depend on prompting.

The Python implementation lives in `sgrn/python/prompt`. The runnable service
entrypoint is exposed from `sgrn/apps/prompt`.

The service communicates with the gateway and datastore only through their
public HTTP APIs. It may run with either peer absent.
