"""Application entrypoint for the standalone SGRN prompt service.

The implementation remains in the Python product package so it can be
installed and released independently from the C++ applications.
"""

from sgrn_prompt.__main__ import main


if __name__ == "__main__":
    import sys

    raise SystemExit(main(sys.argv[1:]))
