import type { SecurityRule } from "./types";

export function ipToInt(t_ip: string): number | null {
  const parts = t_ip.split(".").map(Number);
  if (
    parts.length !== 4 ||
    parts.some((t_p) => Number.isNaN(t_p) || t_p < 0 || t_p > 255)
  ) {
    return null;
  }
  return (
    ((parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3]) >>> 0
  );
}

export function cidrMatch(t_cidr: string, t_ip: string): boolean {
  const parsed = ipToInt(t_ip);
  if (parsed === null) return false;
  const slash = t_cidr.indexOf("/");
  if (slash === -1) {
    const target = ipToInt(t_cidr);
    return target !== null && parsed === target;
  }
  const base = ipToInt(t_cidr.slice(0, slash));
  const bits = Number.parseInt(t_cidr.slice(slash + 1), 10);
  if (base === null || Number.isNaN(bits)) return false;
  const mask = bits === 0 ? 0 : (~0 << (32 - bits)) >>> 0;
  return (parsed & mask) >>> 0 === (base & mask) >>> 0;
}

export function ruleMatchesIp(t_rule: SecurityRule, t_ip: string): boolean {
  if (!t_rule.cidrs || t_rule.cidrs.length === 0) {
    return true;
  }
  return t_rule.cidrs.some((t_cidr) => cidrMatch(t_cidr, t_ip));
}

export function matchSecurityRule(
  t_rule: SecurityRule,
  t_ip: string,
  t_protocol: string,
  t_db: number | null,
): "ALLOW" | "DENY" | null {
  if (t_rule.protocol !== t_protocol) return null;
  if (!ruleMatchesIp(t_rule, t_ip)) return null;
  if (!t_rule.any_db && t_db !== null && !t_rule.dbs.includes(t_db)) {
    return null;
  }
  return t_rule.action;
}
