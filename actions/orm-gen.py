#!/usr/bin/env python3
import sys
from pathlib import Path

ROOT = Path(__file__).parent.parent.resolve()
sys.path.append(str(ROOT))

from scripts.db import buildOrm
from scripts.common import getCondaPrefix

def main():
    print("🚀 [SGRN] Generating ORM Models...")
    prefix = getCondaPrefix("linux")
    buildOrm(ROOT, prefix)
    print("✅ [SGRN] ORM Models generated.")

if __name__ == "__main__":
    main()
