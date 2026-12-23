# sgrn-prompt

Standalone SGRN prompting service.

The implementation is Python and lives under `sgrn/python/prompt`. Install it
with:

```bash
pip install -e sgrn/python/prompt[dev]
python -m sgrn_prompt serve
```

The service is independent of the gateway and datastore. Configure their URLs
when cross-product retrieval or plant actions are needed.
