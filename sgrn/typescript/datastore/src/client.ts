import type {
  AutomatedServiceSession,
  Credentials,
  SgrnResult,
  UploadConstraints,
  UploadResult,
} from "@sgrn/types";
import { ErrorScope, isError } from "@sgrn/types";
import type { ServiceSignInRequest } from "./requests";
import { jsonBody } from "./wire";

declare const Bun: {
  file(path: string): Blob;
  write(path: string, data: ArrayBuffer | Blob | Uint8Array): Promise<void>;
  zstdCompressSync?(data: Uint8Array): Uint8Array;
};

const URLS = {
  sign_in: "/api/v1/auth/automated-service/signin",
  sign_out: "/api/v1/auth/automated-service/signout",
  session: "/api/v1/auth/automated-service/session",
  constraints: "/api/v1/storage/info",
  files: "/api/v1/storage/automated-service/files",
} as const;

export class AutomatedServiceClient {
  private credentials: Credentials;
  public session: AutomatedServiceSession | null = null;
  private jwt: string | null = null;
  private base_url: string;

  constructor(t_credentials: Credentials, t_base_url: string) {
    this.credentials = t_credentials;
    this.base_url = t_base_url.replace(/\/$/, "");
  }

  public setCredentials(t_token: string, t_secret: string): void {
    this.credentials = { token: t_token, secret: t_secret };
    this.jwt = null;
    this.session = null;
  }

  public setBaseUrl(t_base_url: string): void {
    // Never send a token issued by one server to another.
    this.jwt = null;
    this.session = null;
    this.base_url = t_base_url.replace(/\/$/, "");
  }

  public getJwt(): string | null {
    return this.jwt;
  }

  public getCredentials(): Credentials {
    return this.credentials;
  }

  public getBaseUrl(): string {
    return this.base_url;
  }

  async signIn(): Promise<SgrnResult<AutomatedServiceSession>> {
    const sign_in_body: ServiceSignInRequest = {
      token: this.credentials.token,
      secret: this.credentials.secret,
    };
    const res = await this.request<{
      token: string;
      automated_service: Record<string, unknown>;
      automated_service_id?: number;
      session_id?: string;
    }>("POST", URLS.sign_in, sign_in_body, false);

    if (isError(res)) {
      return res;
    }

    const data = res.data;
    this.jwt = data.token;

    const svc_data = data.automated_service ?? {};
    this.session = {
      automated_service_id: (data.automated_service_id ??
        svc_data.id) as number,
      automated_service: svc_data,
      session_id: data.session_id,
    };
    return { data: this.session };
  }

  async signOut(): Promise<SgrnResult<void>> {
    const res = await this.request<{ message: string }>("POST", URLS.sign_out);
    if (isError(res)) {
      return res;
    }
    this.jwt = null;
    this.session = null;
    return { data: undefined };
  }

  async getSession(): Promise<SgrnResult<AutomatedServiceSession>> {
    const res = await this.request<AutomatedServiceSession>(
      "GET",
      URLS.session,
    );
    if (isError(res)) {
      return res;
    }
    this.session = res.data;
    return res;
  }

  async getConstraints(): Promise<SgrnResult<UploadConstraints>> {
    return this.request<UploadConstraints>(
      "GET",
      URLS.constraints,
      undefined,
      false,
    );
  }

  async downloadFile(t_virtual_path: string): Promise<SgrnResult<Response>> {
    try {
      const url = `${this.base_url}${URLS.files}?path=${encodeURIComponent(t_virtual_path)}`;
      const auth_res = this.authHeaders();
      if (isError(auth_res)) {
        return auth_res;
      }

      const res = await fetch(url, { method: "GET", headers: auth_res.data });
      if (!res.ok) {
        return await this.processErrorResponse(res);
      }
      return { data: res };
    } catch (e) {
      return {
        error: `Network error during download: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Network,
      };
    }
  }

  async downloadFileAsBuffer(
    t_virtual_path: string,
  ): Promise<SgrnResult<ArrayBuffer>> {
    const res = await this.downloadFile(t_virtual_path);
    if (isError(res)) {
      return res;
    }
    try {
      const buffer = await res.data.arrayBuffer();
      return { data: buffer };
    } catch (e) {
      return {
        error: `Failed to read download buffer: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  async uploadFile(
    t_file: File | Blob,
    t_virtual_path: string,
  ): Promise<SgrnResult<UploadResult>> {
    try {
      const url = `${this.base_url}${URLS.files}?path=${encodeURIComponent(t_virtual_path)}`;
      const auth_res = this.authHeaders();
      if (isError(auth_res)) {
        return auth_res;
      }

      const fallback_name = t_virtual_path.split("/").pop() ?? "upload";
      const file_name = t_file instanceof File ? t_file.name : fallback_name;

      const form_data = new FormData();
      form_data.append("file", t_file, file_name);

      const dummy_req = new Request("http://l", {
        method: "POST",
        body: form_data,
      });
      const content_type =
        dummy_req.headers.get("content-type") || "multipart/form-data";
      const raw_body = await dummy_req.arrayBuffer();

      // @ts-expect-error Bun-specific API is available in Bun runtimes.
      // zstd is only available under Bun; elsewhere send the body as is.
      const zstd =
        typeof Bun !== "undefined" ? Bun.zstdCompressSync : undefined;
      const compressed_body = zstd ? zstd(new Uint8Array(raw_body)) : raw_body;
      const headers: Record<string, string> = {
        ...auth_res.data,
        "Content-Type": content_type,
      };
      if (zstd) headers["Content-Encoding"] = "zstd";
      const res = await fetch(url, {
        method: "POST",
        headers,
        body: compressed_body as BodyInit,
      });
      if (!res.ok) {
        return await this.processErrorResponse(res);
      }
      const data = (await res.json()) as UploadResult;
      return { data };
    } catch (e) {
      return {
        error: `Upload failed: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Network,
      };
    }
  }

  async uploadFileFromDisk(
    t_file_path: string,
    t_virtual_path?: string,
  ): Promise<SgrnResult<UploadResult>> {
    try {
      const bun_file = Bun.file(t_file_path);
      const file_name = t_file_path.split("/").pop() ?? "upload";
      const dest = t_virtual_path ?? `/${file_name}`;

      return await this.uploadFile(bun_file, dest);
    } catch (e) {
      return {
        error: `Failed to read file from disk: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.FileSystem,
      };
    }
  }

  async downloadFileToDisk(
    t_virtual_path: string,
    t_output_path: string,
  ): Promise<SgrnResult<void>> {
    const res = await this.downloadFileAsBuffer(t_virtual_path);
    if (isError(res)) {
      return res;
    }
    try {
      await Bun.write(t_output_path, res.data);
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to write file to disk: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.FileSystem,
      };
    }
  }

  private authHeaders(): SgrnResult<Record<string, string>> {
    if (!this.jwt) {
      return {
        error: "Not signed in – call signIn() first.",
        scope: ErrorScope.Authentication,
      };
    }
    return { data: { Authorization: `Bearer ${this.jwt}` } };
  }

  private async request<T>(
    t_method: "GET" | "POST" | "PUT" | "PATCH" | "DELETE",
    t_path: string,
    t_body?: object,
    t_auth = true,
  ): Promise<SgrnResult<T>> {
    try {
      const url = `${this.base_url}${t_path}`;
      const headers: Record<string, string> = {
        Accept: "application/json",
      };
      let body: BodyInit | undefined;
      if (t_body !== undefined) {
        const encoded = jsonBody(t_body);
        Object.assign(headers, encoded.headers);
        body = encoded.body;
      }

      if (t_auth) {
        const auth_res = this.authHeaders();
        if (isError(auth_res)) {
          return auth_res;
        }
        Object.assign(headers, auth_res.data);
      }

      const res = await fetch(url, {
        method: t_method,
        headers,
        body,
      });

      if (!res.ok) {
        return await this.processErrorResponse(res);
      }

      if (res.status === 204) return { data: undefined as unknown as T };

      const data = (await res.json()) as T;
      return { data };
    } catch (e) {
      return {
        error: `Request failed: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Network,
      };
    }
  }

  private async processErrorResponse(
    t_res: Response,
  ): Promise<SgrnResult<any>> {
    const contentType = t_res.headers.get("Content-Type") || "";

    if (t_res.status === 502 || t_res.status === 503 || t_res.status === 504) {
      return {
        error: `Server is currently unavailable (${t_res.status}: ${t_res.statusText})`,
        scope: ErrorScope.Network,
      };
    }

    try {
      if (contentType.includes("application/json")) {
        const data = await t_res.json();
        return {
          error: data.error || `HTTP ${t_res.status}: ${t_res.statusText}`,
          scope: data.scope || this.mapStatusToScope(t_res.status),
        };
      }
      const text = await t_res.text().catch(() => t_res.statusText);
      return {
        error:
          text.slice(0, 100) || `HTTP ${t_res.status}: ${t_res.statusText}`,
        scope: this.mapStatusToScope(t_res.status),
      };
    } catch {
      return {
        error: `HTTP ${t_res.status}: ${t_res.statusText}`,
        scope: this.mapStatusToScope(t_res.status),
      };
    }
  }

  private mapStatusToScope(t_status: number): ErrorScope {
    if (t_status === 401) return ErrorScope.Authentication;
    if (t_status === 403) return ErrorScope.Authorization;
    if (t_status >= 502) return ErrorScope.Network;
    return ErrorScope.Unknown;
  }
}
