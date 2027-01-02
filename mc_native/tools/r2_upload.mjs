// Zero-dependency Cloudflare R2 S3-compatible uploader (single PUT for <=8 MB,
// sequential 8 MB multipart upload with Keep-Alive and retries for larger files).
// Usage: node mc_native/tools/r2_upload.mjs "localPath|objectKey|contentType" ...
import crypto from 'node:crypto';
import fs from 'node:fs';
import https from 'node:https';

const ACCOUNT_ID = process.env.R2_ACCOUNT_ID;
const BUCKET = process.env.R2_BUCKET;
const ACCESS_KEY = process.env.R2_ACCESS_KEY_ID;
const SECRET_KEY = process.env.R2_SECRET_ACCESS_KEY;
const SESSION_TOKEN = process.env.R2_SESSION_TOKEN || '';

if (!ACCOUNT_ID || !BUCKET || !ACCESS_KEY || !SECRET_KEY) {
  console.error('Missing required R2_ACCOUNT_ID / R2_BUCKET / R2_ACCESS_KEY_ID / R2_SECRET_ACCESS_KEY');
  process.exit(1);
}

const HOST = `${ACCOUNT_ID}.r2.cloudflarestorage.com`;
const REGION = 'auto';
const SERVICE = 's3';
const PART_SIZE = 8 * 1024 * 1024;
const MAX_RETRIES = 6;
const agent = new https.Agent({ keepAlive: true, maxSockets: 2 });

function sha256Hex(data) {
  return crypto.createHash('sha256').update(data).digest('hex');
}

function hmac(key, data) {
  return crypto.createHmac('sha256', key).update(data).digest();
}

function awsEncode(str) {
  return encodeURIComponent(str).replace(/[!'()*]/g, c => '%' + c.charCodeAt(0).toString(16).toUpperCase());
}

function amzDateNow() {
  const iso = new Date().toISOString().replace(/[:-]|\.\d{3}/g, '');
  return { amzDate: iso, dateStamp: iso.slice(0, 8) };
}

function canonicalQuery(params) {
  return Object.keys(params)
    .sort()
    .map(k => `${awsEncode(k)}=${awsEncode(params[k])}`)
    .join('&');
}

function signedRequest({ method, key, query = {}, body = Buffer.alloc(0), extraHeaders = {} }) {
  return new Promise((resolve, reject) => {
    const { amzDate, dateStamp } = amzDateNow();
    const payloadHash = sha256Hex(body);
    const encKey = key.split('/').map(awsEncode).join('/');
    const canonicalUri = `/${awsEncode(BUCKET)}/${encKey}`;
    const cQuery = canonicalQuery(query);
    const fullPath = cQuery ? `${canonicalUri}?${cQuery}` : canonicalUri;

    const headers = {
      host: HOST,
      'x-amz-content-sha256': payloadHash,
      'x-amz-date': amzDate,
    };
    if (SESSION_TOKEN) {
      headers['x-amz-security-token'] = SESSION_TOKEN;
    }
    for (const [k, v] of Object.entries(extraHeaders)) {
      headers[k.toLowerCase()] = String(v);
    }

    const signedHeaderNames = Object.keys(headers).sort();
    const canonicalHeaders = signedHeaderNames.map(k => `${k}:${headers[k].trim()}\n`).join('');
    const signedHeadersStr = signedHeaderNames.join(';');

    const canonicalRequest = [
      method,
      canonicalUri,
      cQuery,
      canonicalHeaders,
      signedHeadersStr,
      payloadHash,
    ].join('\n');

    const credentialScope = `${dateStamp}/${REGION}/${SERVICE}/aws4_request`;
    const stringToSign = [
      'AWS4-HMAC-SHA256',
      amzDate,
      credentialScope,
      sha256Hex(canonicalRequest),
    ].join('\n');

    const kDate = hmac(`AWS4${SECRET_KEY}`, dateStamp);
    const kRegion = hmac(kDate, REGION);
    const kService = hmac(kRegion, SERVICE);
    const kSigning = hmac(kService, 'aws4_request');
    const signature = crypto.createHmac('sha256', kSigning).update(stringToSign).digest('hex');

    headers.authorization = `AWS4-HMAC-SHA256 Credential=${ACCESS_KEY}/${credentialScope}, SignedHeaders=${signedHeadersStr}, Signature=${signature}`;
    headers['content-length'] = String(body.length);

    const req = https.request(
      { hostname: HOST, port: 443, path: fullPath, method, headers, agent, timeout: 120000 },
      res => {
        const chunks = [];
        res.on('data', c => chunks.push(c));
        res.on('end', () => {
          const text = Buffer.concat(chunks).toString('utf8');
          if (res.statusCode >= 200 && res.statusCode < 300) {
            resolve({ status: res.statusCode, headers: res.headers, body: text });
          } else {
            reject(new Error(`HTTP ${res.statusCode} ${method} ${fullPath}: ${text.slice(0, 500)}`));
          }
        });
      }
    );
    req.on('timeout', () => req.destroy(new Error('Request timeout')));
    req.on('error', reject);
    if (body.length > 0) req.write(body);
    req.end();
  });
}

async function readPart(fd, offset, length) {
  const buf = Buffer.allocUnsafe(length);
  let total = 0;
  while (total < length) {
    const n = fs.readSync(fd, buf, total, length - total, offset + total);
    if (n <= 0) break;
    total += n;
  }
  return total === length ? buf : buf.subarray(0, total);
}

async function withRetries(label, fn) {
  let lastErr = null;
  for (let attempt = 1; attempt <= MAX_RETRIES; attempt++) {
    try {
      return await fn();
    } catch (err) {
      lastErr = err;
      console.warn(`[RETRY] ${label} attempt ${attempt}/${MAX_RETRIES}: ${err.message}`);
      if (attempt < MAX_RETRIES) {
        await new Promise(r => setTimeout(r, Math.min(10000, 1000 * attempt)));
      }
    }
  }
  throw lastErr;
}

async function uploadFile(localPath, key, contentType) {
  const totalBytes = fs.statSync(localPath).size;
  const mb = (totalBytes / 1048576).toFixed(2);
  const t0 = Date.now();

  if (totalBytes <= PART_SIZE) {
    console.log(`[PUT] ${key} (${totalBytes} bytes)`);
    const body = fs.readFileSync(localPath);
    await withRetries(key, () =>
      signedRequest({ method: 'PUT', key, body, extraHeaders: { 'content-type': contentType } })
    );
    const sec = ((Date.now() - t0) / 1000).toFixed(1);
    console.log(`[DONE] ${key} uploaded in ${sec}s`);
    return;
  }

  const totalParts = Math.ceil(totalBytes / PART_SIZE);
  console.log(`[START] ${key} (${mb} MB, ${totalParts} parts)`);

  const initRes = await withRetries(`${key} init`, () =>
    signedRequest({ method: 'POST', key, query: { uploads: '' }, extraHeaders: { 'content-type': contentType } })
  );
  const m = initRes.body.match(/<UploadId>([^<]+)<\/UploadId>/);
  if (!m) throw new Error(`Failed to parse UploadId: ${initRes.body}`);
  const uploadId = m[1];

  const fd = fs.openSync(localPath, 'r');
  const results = [];
  try {
    for (let partNumber = 1; partNumber <= totalParts; partNumber++) {
      const offset = (partNumber - 1) * PART_SIZE;
      const len = Math.min(PART_SIZE, totalBytes - offset);
      const buf = await readPart(fd, offset, len);
      const res = await withRetries(`${key} part ${partNumber}/${totalParts}`, () =>
        signedRequest({
          method: 'PUT',
          key,
          query: { partNumber: String(partNumber), uploadId },
          body: buf,
        })
      );
      const etag = res.headers.etag;
      if (!etag) throw new Error(`Missing ETag for part ${partNumber}`);
      results.push({ partNumber, etag });
      const sec = ((Date.now() - t0) / 1000).toFixed(1);
      console.log(`[PART] ${key} ${partNumber}/${totalParts} (${Math.round(partNumber / totalParts * 100)}%) ${sec}s`);
    }

    results.sort((a, b) => a.partNumber - b.partNumber);
    const xml =
      '<CompleteMultipartUpload>' +
      results.map(p => `<Part><PartNumber>${p.partNumber}</PartNumber><ETag>${p.etag}</ETag></Part>`).join('') +
      '</CompleteMultipartUpload>';

    await withRetries(`${key} complete`, () =>
      signedRequest({
        method: 'POST',
        key,
        query: { uploadId },
        body: Buffer.from(xml, 'utf8'),
        extraHeaders: { 'content-type': 'application/xml' },
      })
    );
    const elapsed = (Date.now() - t0) / 1000;
    console.log(`[DONE] ${key} uploaded in ${elapsed.toFixed(1)}s (${(totalBytes / 1048576 / Math.max(0.1, elapsed)).toFixed(2)} MB/s)`);
  } catch (err) {
    console.error(`[ABORT] ${key}: ${err.message}`);
    try {
      await signedRequest({ method: 'DELETE', key, query: { uploadId } });
    } catch (ae) {
      console.error(`[ABORT_ERR] ${ae.message}`);
    }
    throw err;
  } finally {
    fs.closeSync(fd);
  }
}

async function main() {
  const args = process.argv.slice(2);
  if (args.length === 0) {
    console.error('Usage: node r2_upload.mjs "localPath|key|contentType" ...');
    process.exit(1);
  }
  for (const spec of args) {
    const [localPath, key, contentType] = spec.split('|');
    if (!localPath || !key || !contentType) throw new Error(`Invalid spec: ${spec}`);
    await uploadFile(localPath, key, contentType);
  }
}

main().catch(err => {
  console.error(err);
  process.exit(1);
});
