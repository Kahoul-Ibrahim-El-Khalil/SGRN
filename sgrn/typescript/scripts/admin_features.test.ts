// For self-signed local TLS certificates, pass NODE_EXTRA_CA_CERTS=/path/to/ca.pem.
const SERVER_URL = (
  process.env.SGRN_SERVER_URL || "http://localhost:5000"
).replace(/\/$/, "");
const ADMIN_EMAIL = process.env.SGRN_ADMIN_EMAIL || "admin@local.com";
const ADMIN_PASSWORD = process.env.SGRN_ADMIN_PASSWORD || "adminroot";

async function runAdminTests() {
  console.log("==========================================");
  console.log("SGRN Datastore Admin Features & Resumable API Test");
  console.log(`Server: ${SERVER_URL}`);
  console.log("==========================================");

  let token: string | null = null;

  // 1. Sign in as Admin User
  console.log("\n[1/5] Signing in as Admin...");
  try {
    const res = await fetch(`${SERVER_URL}/api/v1/auth/user/signin`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ email: ADMIN_EMAIL, password: ADMIN_PASSWORD }),
    });

    if (res.ok) {
      const data = await res.json();
      token = data.token;
      console.log(
        `✓ Admin sign-in successful (token: ${token?.slice(0, 10)}...)`,
      );
    } else {
      console.warn(
        `! Admin sign-in returned HTTP ${res.status}. Proceeding with bearer token if set.`,
      );
      token = process.env.SGRN_BEARER_TOKEN || null;
    }
  } catch (err: any) {
    console.warn(`! Connection warning during sign-in: ${err.message}`);
    token = process.env.SGRN_BEARER_TOKEN || null;
  }

  const auth_headers: Record<string, string> = token
    ? { Authorization: `Bearer ${token}` }
    : {};

  // 2. Test Live Active Sessions (Metaprobe)
  console.log(
    "\n[2/5] Testing Live Active Sessions (GET /api/v1/admin/metaprobe/sessions)...",
  );
  try {
    const res = await fetch(`${SERVER_URL}/api/v1/admin/metaprobe/sessions`, {
      method: "GET",
      headers: { ...auth_headers },
    });

    if (res.ok) {
      const sessions = await res.json();
      console.log(
        `✓ Live Active Sessions fetched successfully: ${Array.isArray(sessions) ? sessions.length : 0} active session(s)`,
      );
      if (Array.isArray(sessions) && sessions.length > 0) {
        console.log(
          `   Sample session actor: ${sessions[0].actor_name} (${sessions[0].actor_type})`,
        );
      }
    } else {
      console.error(`✗ Metaprobe sessions failed with HTTP ${res.status}`);
    }
  } catch (err: any) {
    console.error(`✗ Metaprobe sessions test error: ${err.message}`);
  }

  // 3. Test Webhooks API (List, Register, Delete)
  console.log("\n[3/5] Testing Webhooks API...");
  let registered_webhook_id: number | null = null;
  try {
    // List existing webhooks
    const list_res = await fetch(`${SERVER_URL}/api/v1/admin/webhooks`, {
      method: "GET",
      headers: { ...auth_headers },
    });
    if (list_res.ok) {
      const webhooks = await list_res.json();
      console.log(
        `✓ Listed webhooks: ${Array.isArray(webhooks) ? webhooks.length : 0} webhook(s) found`,
      );
    }

    // Register a test webhook
    const test_webhook_url = "https://example.com/sgrn-test-webhook";
    const reg_res = await fetch(`${SERVER_URL}/api/v1/admin/webhooks`, {
      method: "POST",
      headers: { "Content-Type": "application/json", ...auth_headers },
      body: JSON.stringify({
        url: test_webhook_url,
        secret: "test-secret-key-123",
      }),
    });

    if (reg_res.status === 201 || reg_res.ok) {
      const data = await reg_res.json();
      registered_webhook_id = data.id;
      console.log(
        `✓ Registered test webhook successfully (ID: ${registered_webhook_id}, URL: ${test_webhook_url})`,
      );
    } else {
      console.error(
        `✗ Webhook registration failed with HTTP ${reg_res.status}`,
      );
    }

    // Delete the test webhook if created
    if (registered_webhook_id !== null) {
      const del_res = await fetch(
        `${SERVER_URL}/api/v1/admin/webhooks/${registered_webhook_id}`,
        {
          method: "DELETE",
          headers: { ...auth_headers },
        },
      );
      if (del_res.ok) {
        console.log(
          `✓ Deleted test webhook successfully (ID: ${registered_webhook_id})`,
        );
      } else {
        console.error(`✗ Webhook deletion failed with HTTP ${del_res.status}`);
      }
    }
  } catch (err: any) {
    console.error(`✗ Webhooks API test error: ${err.message}`);
  }

  // 4. Test Resumable Chunked Upload API
  console.log("\n[4/5] Testing Resumable Chunked Upload API...");
  try {
    const test_file_name = `test_resumable_${Date.now()}.bin`;
    const dummy_chunk_size = 1024 * 1024; // 1MB chunk
    const totalSize = dummy_chunk_size * 2; // 2MB total file size

    // Init upload session
    const init_res = await fetch(`${SERVER_URL}/api/v1/storage/upload/init`, {
      method: "POST",
      headers: { "Content-Type": "application/json", ...auth_headers },
      body: JSON.stringify({
        filename: test_file_name,
        target_path: "/",
        total_size: totalSize,
        chunk_size: dummy_chunk_size,
      }),
    });

    if (init_res.ok) {
      const init_data = await init_res.json();
      const uploadId = init_data.upload_id;
      console.log(
        `✓ Initialized upload session (upload_id: ${uploadId}, total_chunks: ${init_data.total_chunks})`,
      );

      // Upload Chunk 0
      const chunk_data = new Uint8Array(dummy_chunk_size).fill(65); // 'A'
      const chunk_res = await fetch(
        `${SERVER_URL}/api/v1/storage/upload/chunk?upload_id=${uploadId}&chunk_index=0`,
        {
          method: "PUT",
          headers: {
            "Content-Type": "application/octet-stream",
            ...auth_headers,
          },
          body: chunk_data,
        },
      );

      if (chunk_res.ok) {
        console.log(`✓ Chunk 0 uploaded successfully`);
      } else {
        console.error(
          `✗ Uploading chunk 0 failed with HTTP ${chunk_res.status}`,
        );
      }

      // Check upload status
      const status_res = await fetch(
        `${SERVER_URL}/api/v1/storage/upload/status?upload_id=${uploadId}`,
        {
          method: "GET",
          headers: { ...auth_headers },
        },
      );

      if (status_res.ok) {
        const status_data = await status_res.json();
        console.log(
          `✓ Upload status retrieved: ${status_data.uploaded_chunks_count}/${status_data.total_chunks} chunks uploaded`,
        );
      }

      // Upload Chunk 1
      const chunk_res1 = await fetch(
        `${SERVER_URL}/api/v1/storage/upload/chunk?upload_id=${uploadId}&chunk_index=1`,
        {
          method: "PUT",
          headers: {
            "Content-Type": "application/octet-stream",
            ...auth_headers,
          },
          body: chunk_data,
        },
      );
      if (chunk_res1.ok) {
        console.log(`✓ Chunk 1 uploaded successfully`);
      }

      // Complete upload session
      const complete_res = await fetch(
        `${SERVER_URL}/api/v1/storage/upload/complete`,
        {
          method: "POST",
          headers: { "Content-Type": "application/json", ...auth_headers },
          body: JSON.stringify({ upload_id: uploadId }),
        },
      );

      if (complete_res.ok) {
        console.log(
          `✓ Completed upload session successfully (${test_file_name})`,
        );
      } else {
        console.error(
          `✗ Completing upload session failed with HTTP ${complete_res.status}`,
        );
      }
    } else {
      console.error(
        `✗ Initializing upload session failed with HTTP ${init_res.status}`,
      );
    }
  } catch (err: any) {
    console.error(`✗ Resumable upload test error: ${err.message}`);
  }

  // 5. Test Resumable Download (HTTP Range Request)
  console.log("\n[5/5] Testing Resumable Download (Range: bytes=0-100)...");
  try {
    const dl_res = await fetch(`${SERVER_URL}/api/v1/storage/files?path=/`, {
      method: "GET",
      headers: { Range: "bytes=0-100", ...auth_headers },
    });

    if (dl_res.status === 206 || dl_res.ok) {
      console.log(
        `✓ Range download request returned status ${dl_res.status} (Content-Range: ${dl_res.headers.get("content-range") || "n/a"})`,
      );
    } else {
      console.log(`! Download request returned HTTP ${dl_res.status}`);
    }
  } catch (err: any) {
    console.error(`✗ Resumable download test error: ${err.message}`);
  }

  console.log("\n==========================================");
  console.log("Admin Features & Resumable API Test Completed.");
  console.log("==========================================");
}

runAdminTests().catch((t_e) => {
  console.error("Test execution failed:", t_e);
  process.exit(1);
});
