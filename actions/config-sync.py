#!/usr/bin/env python3
import sys
import argparse
from pathlib import Path

ROOT = Path(__file__).parent.parent.resolve()
sys.path.append(str(ROOT))

from scripts.deploy import syncConfigs, deploySystemd, deployPrompt, deployPlatform
from scripts.common import getCondaPrefix

def main():
    parser = argparse.ArgumentParser(description="Sync SGRN configurations")
    parser.add_argument("--platform", choices=["linux", "win64"], default="linux")
    parser.add_argument("--systemd", action="store_true", help="Also deploy systemd services (requires sudo)")
    parser.add_argument("--no-prompt", action="store_true",
                        help="Do not install the independently deployable prompt service when deploying systemd")
    parser.add_argument("--no-platform", action="store_true",
                        help="Do not install the SGRN control-plane front when deploying systemd")
    args = parser.parse_args()

    print(f"🚀 [SGRN] Syncing Configurations for {args.platform}...")
    prefix = getCondaPrefix(args.platform)
    
    syncConfigs(ROOT, prefix)
    
    if args.systemd:
        if not args.no_platform:
            deployPlatform(ROOT)
        if not args.no_prompt:
            deployPrompt(ROOT)
        deploySystemd(ROOT)
        
    print("✅ [SGRN] Configurations synced.")

if __name__ == "__main__":
    main()
