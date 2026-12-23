-- Password hardening: bcrypt cost 12 and explicit first-login/change marker.
ALTER TABLE core.users
    ADD COLUMN IF NOT EXISTS must_change_password boolean NOT NULL DEFAULT false;

CREATE OR REPLACE FUNCTION core.hash_password () RETURNS trigger LANGUAGE plpgsql AS $$
BEGIN
  IF new.password IS NOT NULL
    AND left(new.password, 4) <> '$2a$'
    AND left(new.password, 4) <> '$2b$' THEN
    new.password := crypt(new.password, gen_salt('bf', 12));
  END IF;
  RETURN new;
END;
$$;

DROP TRIGGER IF EXISTS trg_hash_password ON core.users;
CREATE TRIGGER trg_hash_password BEFORE INSERT OR UPDATE OF password ON core.users
FOR EACH ROW EXECUTE FUNCTION core.hash_password();

UPDATE core.users
SET must_change_password = true
WHERE email = 'admin@local.com'
  AND password = crypt('adminroot', password);
