# Python prompt product

This directory is the independently installable Python implementation of
`sgrn-prompt`.

```bash
pip install -e 'sgrn/python/prompt[dev]'
python -m sgrn_prompt serve
```

The service has no private dependency on the datastore or gateway. It uses
their public APIs when configured and remains usable in standalone/offline
modes otherwise.
