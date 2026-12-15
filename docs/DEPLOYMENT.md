# Production deployment

This deployment keeps the two repositories separate:

- `lockstep`: Drogon API on Google Cloud Run, PostgreSQL on Neon, Redis on Upstash.
- `lockstep-frontend`: Angular static site and `/v1/*` + `/p/*` proxy on Cloudflare Pages.

The checked-in Cloud Run image uses Debian Bookworm and builds the CMake target `lockstep`. It reads the pooled PostgreSQL `DATABASE_URL` (or individual `DB_*` settings as a fallback) and separate `REDIS_*` settings. It does not parse an Upstash `REDIS_URL`; the container uses the `REDIS_TLS_HOST` and `REDIS_TLS_PORT` settings to create a verified TLS tunnel.

## 1. Prepare Neon and Upstash

1. Create a Neon PostgreSQL project in its AWS `eu-central-1` (Frankfurt) region if available for your account. Create a database and note its **direct** and **pooled** connection details. This deployment uses Google Cloud Run region `europe-west3` (Frankfurt).
2. Run the seven checked-in migrations, in filename order, against the direct Neon connection. From the `lockstep` repository root:

   ```sh
   export NEON_DIRECT_URL='postgresql://USER:PASSWORD@HOST/DB?sslmode=require'
   for migration in db/migrations/*.sql; do
     psql "$NEON_DIRECT_URL" -v ON_ERROR_STOP=1 -f "$migration"
   done
   ```

   Keep `NEON_DIRECT_URL` private. The app should use Neon’s pooled hostname, not the direct hostname. Save Neon’s pooled connection URL for the `lockstep-database-url` Secret Manager secret below.
3. Create an Upstash Redis database in EU Central (Frankfurt) if available, near Neon. Record the endpoint hostname, TLS port (usually `6379`), username (usually `default`), and password. This image opens a local Redis connection for Drogon and tunnels it to Upstash over verified TLS using `stunnel`; configure `REDIS_TLS_HOST`, `REDIS_TLS_PORT`, `REDIS_USER`, and `REDIS_PASSWORD`. Do not set `REDIS_HOST` / `REDIS_PORT` to the public Upstash endpoint.

PostgreSQL TLS is enabled with `PGSSLMODE=require`. The Redis tunnel validates the Upstash certificate chain and hostname.

## 2. Create GCP resources

Install and authenticate the Google Cloud CLI, select a project with billing enabled, and choose `europe-west3` for this deployment. Since you have already run the setup commands in this section, do not rerun them unless a verification step below shows a resource is missing.

```sh
export PROJECT_ID='your-gcp-project-id'
export REGION='europe-west3'
gcloud auth login
gcloud config set project "$PROJECT_ID"
gcloud services enable run.googleapis.com artifactregistry.googleapis.com cloudbuild.googleapis.com secretmanager.googleapis.com
```

Create an Artifact Registry Docker repository (skip this if it already exists):

```sh
gcloud artifacts repositories create lockstep-repo \
  --repository-format=docker \
  --location="$REGION" \
  --description='Lockstep API container images'
```

Create a runtime service account and grant access to Secret Manager:

```sh
gcloud iam service-accounts create lockstep-runtime \
  --display-name='Lockstep Cloud Run runtime'
gcloud projects add-iam-policy-binding "$PROJECT_ID" \
  --member="serviceAccount:lockstep-runtime@$PROJECT_ID.iam.gserviceaccount.com" \
  --role='roles/secretmanager.secretAccessor'
```

In **Google Cloud Console → Security → Secret Manager**, create these four secrets and add their values as secret versions:

- `lockstep-database-url` — the complete Neon **pooled** PostgreSQL URL, including its username and password (use the pooled hostname and require TLS, for example with `sslmode=require`).
- `lockstep-redis-password` — the Upstash **TCP** password from the database's connection details.
- `lockstep-jwt-secret` — a unique random signing key (at least 32 random bytes).
- `lockstep-worker-secret` — a different unique random value for scheduled worker requests.

Generate the JWT and worker secrets independently with `openssl rand -hex 32`. Do not put secrets in source control, image build arguments, or the `--set-env-vars` argument. The app reads `DATABASE_URL`, so store the whole URL as a secret rather than exposing the database password in a normal environment variable. The Cloud Run runtime service account created earlier must have Secret Manager Secret Accessor access.

## 3. Build and deploy the API

From the `lockstep` repository root, set the values in your current shell if needed, then verify the Artifact Registry repository exists in `europe-west3`. Artifact Registry repositories are regional; if you created `lockstep-repo` in another region, create a repository in this region or change `IMAGE` to use the existing repository's region. The repository's `.gcloudignore` reuses `.gitignore` and `.dockerignore` so local credentials and generated directories are excluded. To inspect the upload manifest before a build, run `gcloud meta list-files-for-upload`; this helps distinguish upload time from the remote Docker/vcpkg build time.

```sh
export REGION='europe-west3'
export PROJECT_ID='your-gcp-project-id'

# Verify the repository exists in this region.
gcloud artifacts repositories describe lockstep-repo --location="$REGION"

# Only if the repository is missing in europe-west3, run:
# gcloud artifacts repositories create lockstep-repo --repository-format=docker --location="$REGION" --description='Lockstep API container images'

export IMAGE="$REGION-docker.pkg.dev/$PROJECT_ID/lockstep-repo/lockstep:latest"
gcloud meta list-files-for-upload
gcloud builds submit --region="$REGION" --tag "$IMAGE"
```

Deploy it, replacing the clearly marked **non-secret** values. `REDIS_TLS_HOST` must be the Upstash hostname only (no `:6379`); the port is configured separately. Set `REDIS_USER` to the username shown in Upstash TCP connection details (commonly `default`; use a custom username only if it exists and is enabled). Use the final frontend domain for `CHECKOUT_SPA_BASE_URL`, `SHORT_BASE_URL`, and `CORS_ALLOWED_ORIGIN`:

```sh
gcloud run deploy lockstep \
  --image "$IMAGE" \
  --region "$REGION" \
  --platform managed \
  --allow-unauthenticated \
  --service-account="lockstep-runtime@$PROJECT_ID.iam.gserviceaccount.com" \
  --port 8080 \
  --cpu 1 \
  --memory 512Mi \
  --min-instances 0 \
  --max-instances 3 \
  --concurrency 80 \
  --timeout 3600 \
  --set-env-vars="DB_POOL_SIZE=4,REDIS_TLS_HOST=YOUR_UPSTASH_HOSTNAME_ONLY,REDIS_TLS_PORT=6379,REDIS_USER=YOUR_UPSTASH_TCP_USERNAME,REDIS_DB=0,REDIS_POOL_SIZE=2,SHORT_BASE_URL=https://lockstep.example.com,CHECKOUT_SPA_BASE_URL=https://lockstep.example.com,CORS_ALLOWED_ORIGIN=https://lockstep.example.com" \
  --set-secrets="DATABASE_URL=lockstep-database-url:latest,REDIS_PASSWORD=lockstep-redis-password:latest,JWT_SECRET=lockstep-jwt-secret:latest,WORKER_SECRET=lockstep-worker-secret:latest"
```

Cloud Run injects `PORT`; the backend now binds to that port on `0.0.0.0`. After deployment, copy the service URL printed by `gcloud run deploy`, then check `https://YOUR_CLOUD_RUN_URL/health`. It should report PostgreSQL and Redis as up. Do not proceed to frontend testing until both are healthy.

`/health` currently returns HTTP 200 even when a dependency reports an error in its JSON body, so inspect both dependency fields rather than relying only on the status code.

## 4. Deploy the Angular site and proxy on Cloudflare Workers

The `lockstep-frontend` repository uses a standard Cloudflare Worker (`worker.js`) with Workers Static Assets, configured by `wrangler.jsonc`. The Worker proxies `/v1/*` and `/p/*` to Cloud Run and sends other requests to Angular's static assets. SPA history fallback is configured in Wrangler's assets settings; this deployment does not use Pages Functions.

From the `lockstep-frontend` repository root:

```sh
npm ci
npm run build
npx wrangler login
npx wrangler deploy
```

The Angular build output is `dist/` (the `browser` output path is `.`). Wrangler uploads that directory as the `ASSETS` binding. Set `LOCKSTEP_BACKEND_URL` in the Cloudflare Worker’s **Settings → Variables and Secrets** to the Cloud Run service origin, for example `https://YOUR_CLOUD_RUN_URL`, with no path. `keep_vars` in `wrangler.jsonc` preserves dashboard-managed variables during Wrangler deployments. The variable must be available to the production Worker.

After deployment, add the production hostname (for example, `lockstep.example.com`) to the Worker under **Settings → Domains & Routes** as a custom domain. Update the Cloud Run `SHORT_BASE_URL`, `CHECKOUT_SPA_BASE_URL`, and `CORS_ALLOWED_ORIGIN` values to that exact frontend domain if they differ, then redeploy/update the service.

The frontend uses relative `/v1/...` and `/p/...` paths, so no API URL is compiled into Angular. The static asset configuration sends API and payment-link prefixes through the Worker before asset lookup and uses Angular's `index.html` for client-side route fallback. This project has a web app manifest but does not configure Angular’s service worker/offline caching.

## 5. Schedule background workers

The app exposes authenticated worker endpoints. In cron-job.org (or another scheduler), create two POST jobs directly against the Cloud Run service URL:

| Schedule | URL | Header |
| --- | --- | --- |
| Every 1–2 minutes | `/internal/workers/outbox/flush` | `X-Worker-Secret: <value of lockstep-worker-secret>` |
| Every 5 minutes | `/internal/workers/schedules/run` | `X-Worker-Secret: <value of lockstep-worker-secret>` |

Keep the header value private. Confirm successful runs from the scheduler’s response history and Cloud Run logs. Do not route these jobs through the Pages proxy.

## 6. Verify the complete deployment

1. Check `GET https://YOUR_CLOUD_RUN_URL/health` and confirm both dependencies are up.
2. Open the Cloudflare Pages domain and test registration/login, a transfer, and a short-link flow.
3. Check browser developer tools to confirm API requests use the Pages domain (`/v1/...`) and are not blocked by CORS.
4. Keep `/v1/stream` open long enough to see live events. The backend sends an SSE heartbeat every 25 seconds.
5. Confirm both scheduled workers execute and return successful JSON responses.

For a local image smoke test, create an untracked `.env` with the required local or staging settings, then run `docker build -t lockstep .` and `docker run --rm -p 8080:8080 --env-file .env lockstep`. Never use production credentials in a local environment.
