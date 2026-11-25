-- ============================================================================
-- core.index_effective — single source of truth for index/search permission.
-- ============================================================================
-- Semantics (see migration 013/014):
--   * platform / organisation / domain admins override ACLs.
--   * can_read is mandatory for both indexing and searching.
--   * explicit deny anywhere (file, directory chain, domain) wins.
--   * otherwise the most specific explicit allow wins (file > nearest dir >
--     domain), then the domain index_mode/search_mode default, then the
--     legacy core.user_domain_permissions flags.
--   * can_write never implies can_index.
--   * encrypted files are not indexed unless the domain has
--     index_encrypted = true.
-- ============================================================================

create or replace function core.index_acl_decision(
  p_user_id bigint,
  p_service_id bigint,
  p_organisation text,
  p_target_type text,
  p_target_id bigint
) returns table(index_deny boolean, index_allow boolean, search_deny boolean, search_allow boolean)
language sql stable security definer set search_path = public, core, storage as $$
  select
    coalesce(bool_or(a.effect = 'deny' or a.can_index is false), false) as index_deny,
    coalesce(bool_or(a.effect = 'grant' and a.can_index is true), false) as index_allow,
    coalesce(bool_or(a.effect = 'deny' or a.can_search is false), false) as search_deny,
    coalesce(bool_or(a.effect = 'grant' and a.can_search is true), false) as search_allow
  from core.index_acl a
  where a.organisation = p_organisation
    and a.target_type = p_target_type
    and a.target_id = p_target_id
    and (
      (a.subject_type = 'user' and a.subject_id = p_user_id)
      or (a.subject_type = 'service' and p_service_id is not null and a.subject_id = p_service_id)
      or (a.subject_type = 'role' and a.subject_id in (
            select ur.role_id from core.user_roles ur
            where ur.user_id = p_user_id
               or (p_service_id is not null and ur.automated_service_id = p_service_id)))
    );
$$;

create or replace function core.index_effective(
  p_user_id bigint,
  p_file_id bigint,
  p_service_id bigint default null
) returns table(can_index boolean, can_search boolean, reason text)
language plpgsql stable security definer set search_path = public, core, storage as $$
declare
  v_org text;
  v_domain text;
  v_domain_id int;
  v_dir_id bigint;
  v_full_path text;
  v_owner_user int;
  v_owner_service int;
  v_is_encrypted boolean;
  v_index_mode text;
  v_search_mode text;
  v_index_encrypted boolean;
  v_admin int := 0;
  v_can_read boolean := false;
  v_idx_deny boolean := false;
  v_srch_deny boolean := false;
  v_idx_allow boolean;
  v_srch_allow boolean;
  v_idx boolean;
  v_srch boolean;
  v_reason text;
  v_legacy_index boolean;
  v_legacy_search boolean;
  v_dir bigint;
  r record;
begin
  select coalesce(d.organisation, u.organisation, a.organisation),
         coalesce(d.name, f.domain, u.domain, 'default'),
         f.domain_id, f.directory_id, f.full_path, f.user_id, f.automated_service_id,
         f.is_encrypted, d.index_mode, d.search_mode, d.index_encrypted
    into v_org, v_domain, v_domain_id, v_dir_id, v_full_path, v_owner_user, v_owner_service,
         v_is_encrypted, v_index_mode, v_search_mode, v_index_encrypted
  from storage.files f
  left join core.domains d on d.id = f.domain_id
  left join core.users u on u.id = f.user_id
  left join core.automated_services a on a.id = f.automated_service_id
  where f.id = p_file_id;

  if not found then
    return query select false, false, 'file not found';
    return;
  end if;

  v_admin := core.admin_level(p_user_id::int, v_org, v_domain_id);

  -- Read eligibility -------------------------------------------------------
  if v_admin >= 1 then
    v_can_read := true;
  elsif v_domain_id is not null then
    select exists (
      select 1 from core.user_domain_permissions p
      where p.user_id = p_user_id
        and p.organisation = v_org
        and p.domain = v_domain
        and p.can_read
        and (p.allowed_subpath is null or p.allowed_subpath = '' or p.allowed_subpath = '/'
             or v_full_path = p.allowed_subpath
             or starts_with(v_full_path, rtrim(p.allowed_subpath, '/') || '/'))
    ) into v_can_read;
  elsif v_owner_user = p_user_id then
    select coalesce(u.can_read_personal, false) into v_can_read from core.users u where u.id = p_user_id;
  elsif p_service_id is not null and v_owner_service = p_service_id then
    v_can_read := true;
  end if;

  -- Explicit ACLs: file > directory chain (nearest first) > domain ---------
  select * into r from core.index_acl_decision(p_user_id, p_service_id, v_org, 'file', p_file_id);
  v_idx_deny := v_idx_deny or r.index_deny;
  v_srch_deny := v_srch_deny or r.search_deny;
  if v_idx_allow is null and r.index_allow then v_idx_allow := true; end if;
  if v_srch_allow is null and r.search_allow then v_srch_allow := true; end if;

  for v_dir in
    with recursive chain as (
      select d.id, d.parent_id, 0 as depth
      from storage.directories d where d.id = v_dir_id
      union all
      select p.id, p.parent_id, c.depth + 1
      from storage.directories p join chain c on p.id = c.parent_id
    )
    select c.id from chain c order by c.depth
  loop
    select * into r from core.index_acl_decision(p_user_id, p_service_id, v_org, 'directory', v_dir);
    v_idx_deny := v_idx_deny or r.index_deny;
    v_srch_deny := v_srch_deny or r.search_deny;
    if v_idx_allow is null and r.index_allow then v_idx_allow := true; end if;
    if v_srch_allow is null and r.search_allow then v_srch_allow := true; end if;
  end loop;

  if v_domain_id is not null then
    select * into r from core.index_acl_decision(p_user_id, p_service_id, v_org, 'domain', v_domain_id);
    v_idx_deny := v_idx_deny or r.index_deny;
    v_srch_deny := v_srch_deny or r.search_deny;
    if v_idx_allow is null and r.index_allow then v_idx_allow := true; end if;
    if v_srch_allow is null and r.search_allow then v_srch_allow := true; end if;
  end if;

  -- Index decision ---------------------------------------------------------
  if v_idx_deny then
    v_idx := false;
    v_reason := 'explicit index deny';
  elsif v_idx_allow is not null then
    v_idx := v_idx_allow;
    v_reason := 'explicit index allow';
  elsif v_index_mode = 'off' then
    v_idx := false;
    v_reason := 'domain index mode off';
  elsif v_index_mode = 'on' then
    v_idx := true;
    v_reason := 'domain index mode on';
  else
    select coalesce(p.can_index, false) into v_legacy_index
    from core.user_domain_permissions p
    where p.user_id = p_user_id and p.organisation = v_org and p.domain = v_domain
    order by (p.allowed_subpath = '/') desc, length(p.allowed_subpath) desc
    limit 1;
    v_idx := coalesce(v_legacy_index, false);
    v_reason := 'domain index mode opt_in / legacy grant';
  end if;

  -- Search decision --------------------------------------------------------
  if v_srch_deny then
    v_srch := false;
  elsif v_srch_allow is not null then
    v_srch := v_srch_allow;
  elsif v_search_mode = 'off' then
    v_srch := false;
  elsif v_search_mode = 'on' then
    v_srch := true;
  else
    select coalesce(p.can_search, true) into v_legacy_search
    from core.user_domain_permissions p
    where p.user_id = p_user_id and p.organisation = v_org and p.domain = v_domain
    order by (p.allowed_subpath = '/') desc, length(p.allowed_subpath) desc
    limit 1;
    v_srch := coalesce(v_legacy_search, true);
  end if;

  -- Mandatory guards -------------------------------------------------------
  if not v_can_read then
    return query select false, false, 'read permission required';
    return;
  end if;
  if v_is_encrypted and not coalesce(v_index_encrypted, false) then
    return query select false, false, 'encrypted content is not indexable for this domain';
    return;
  end if;

  return query select v_idx, v_srch, v_reason;
end;
$$;

grant execute on function core.index_acl_decision(bigint, bigint, text, text, bigint) to sgrn_datastore;
grant execute on function core.index_effective(bigint, bigint, bigint) to sgrn_datastore;
