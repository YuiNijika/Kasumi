#!/usr/bin/env node

import { createHash } from 'node:crypto';
import { createWriteStream } from 'node:fs';
import {
  copyFile,
  link,
  mkdir,
  rename,
  rm,
  stat
} from 'node:fs/promises';
import path from 'node:path';
import { Readable, Transform } from 'node:stream';
import { pipeline } from 'node:stream/promises';

const DEFAULT_MIRRORS = [
  'https://gh-proxy.com/',
  'https://ghfast.top/'
];
const DEFAULT_TIMEOUT_MS = 10 * 60_000;
const DEFAULT_STALL_TIMEOUT_MS = 15_000;

async function main() {
  const seedDirectories = [];
  const positional = [];
  const argumentsList = process.argv.slice(2);
  for (let index = 0; index < argumentsList.length; index += 1) {
    const argument = argumentsList[index];
    if (argument === '--seed-dir') {
      const directory = argumentsList[index + 1];
      if (directory) {
        seedDirectories.push(directory);
      }
      index += 1;
      continue;
    }
    positional.push(argument);
  }
  const [url, expectedSha512, destination] = positional;
  if (!url || !expectedSha512 || !destination) {
    throw new Error(
      'Usage: vcpkg-download.mjs <url> <sha512> <destination>'
    );
  }

  await mkdir(path.dirname(destination), { recursive: true });
  if (await matchesHash(destination, expectedSha512)) {
    console.error(`[ksm] reusing existing ${path.basename(destination)}`);
    return;
  }
  await rm(destination, { force: true });

  const seeded = await findSeedFile(url, expectedSha512, seedDirectories);
  if (seeded) {
    const reused = await reuseFile(seeded, destination);
    if (reused && (await matchesHash(destination, expectedSha512))) {
      console.error(
        `[ksm] reusing cached ${path.basename(seeded)} from ${path.dirname(seeded)}`
      );
      return;
    }
    await rm(destination, { force: true }).catch(() => {});
  }

  const timeoutMs = readTimeout();
  const stallTimeoutMs = readStallTimeout();
  const sources = [url, ...mirrors(url)];
  const failures = [];
  for (const source of sources) {
    const temporary = `${destination}.${process.pid}-${Date.now()}.part`;
    try {
      console.error(`[ksm] downloading ${source}`);
      await download(source, temporary, timeoutMs, stallTimeoutMs);
      if (!(await matchesHash(temporary, expectedSha512))) {
        throw new Error('SHA512 mismatch');
      }
      await rename(temporary, destination);
      return;
    } catch (error) {
      await rm(temporary, { force: true }).catch(() => {});
      failures.push(`${source}: ${formatError(error)}`);
    }
  }

  throw new Error(
    [
      `Unable to download ${url}.`,
      ...failures.map((failure) => `- ${failure}`),
      'Set KASUMI_VCPKG_MIRRORS to a semicolon-separated list of HTTPS prefixes,',
      'or set it to an empty string to try only the original URL.',
      'Set KASUMI_VCPKG_SEED_DIRS to reuse previously downloaded archives.'
    ].join('\n')
  );
}

async function findSeedFile(url, expectedSha512, seedDirectories) {
  let name;
  try {
    name = decodeURIComponent(path.basename(new URL(url).pathname));
  } catch {
    return undefined;
  }
  const directories = [
    ...seedDirectories,
    ...(process.env.KASUMI_VCPKG_SEED_DIRS ?? '').split(';')
  ]
    .map((value) => value.trim())
    .filter(Boolean);
  for (const directory of directories) {
    const candidate = path.join(directory, name);
    if (await matchesHash(candidate, expectedSha512)) {
      return candidate;
    }
  }
  return undefined;
}

async function reuseFile(source, destination) {
  try {
    await link(source, destination);
    return true;
  } catch {
    try {
      await copyFile(source, destination);
      return true;
    } catch {
      return false;
    }
  }
}

async function download(url, destination, timeoutMs, stallTimeoutMs) {
  const controller = new AbortController();
  let timedOut = false;
  let stalled = false;
  let stallTimer;
  const armStall = () => {
    clearTimeout(stallTimer);
    stallTimer = setTimeout(() => {
      stalled = true;
      controller.abort();
    }, stallTimeoutMs);
  };
  const totalTimer = setTimeout(() => {
    timedOut = true;
    controller.abort();
  }, timeoutMs);
  armStall();
  try {
    const response = await fetch(url, {
      redirect: 'follow',
      signal: controller.signal,
      headers: {
        'user-agent': 'Kasumi-vcpkg-downloader/1.0'
      }
    });
    if (!response.ok || !response.body) {
      await response.body?.cancel().catch(() => {});
      throw new Error(`HTTP ${response.status}`);
    }
    armStall();
    const meter = new Transform({
      transform(chunk, _encoding, callback) {
        armStall();
        callback(null, chunk);
      }
    });
    await pipeline(
      Readable.fromWeb(response.body),
      meter,
      createWriteStream(destination)
    );
  } catch (error) {
    if (stalled) {
      throw new Error(`download stalled for ${stallTimeoutMs}ms`);
    }
    if (timedOut) {
      throw new Error(`download timed out after ${timeoutMs}ms`);
    }
    throw error;
  } finally {
    clearTimeout(totalTimer);
    clearTimeout(stallTimer);
  }
}

async function matchesHash(file, expected) {
  try {
    const metadata = await stat(file);
    if (!metadata.isFile()) {
      return false;
    }
    const digest = createHash('sha512');
    const { createReadStream } = await import('node:fs');
    await pipeline(createReadStream(file), digest);
    return digest.digest('hex').toLowerCase() === expected.toLowerCase();
  } catch {
    return false;
  }
}

function mirrors(url) {
  const configured = process.env.KASUMI_VCPKG_MIRRORS;
  const prefixes = configured === undefined
    ? DEFAULT_MIRRORS
    : configured
        .split(';')
        .map((value) => value.trim())
        .filter(Boolean);
  return prefixes
    .map((prefix) => `${prefix}${url}`)
    .filter((source) => source !== url);
}

function readTimeout() {
  const parsed = Number(process.env.KASUMI_VCPKG_TIMEOUT_MS);
  if (
    Number.isSafeInteger(parsed) &&
    parsed > 0 &&
    parsed <= 10 * 60_000
  ) {
    return parsed;
  }
  return DEFAULT_TIMEOUT_MS;
}

function readStallTimeout() {
  const parsed = Number(process.env.KASUMI_VCPKG_STALL_TIMEOUT_MS);
  if (
    Number.isSafeInteger(parsed) &&
    parsed >= 1_000 &&
    parsed <= 2 * 60_000
  ) {
    return parsed;
  }
  return DEFAULT_STALL_TIMEOUT_MS;
}

function formatError(error) {
  if (error?.name === 'AbortError') {
    return 'request timed out';
  }
  return error instanceof Error ? error.message : String(error);
}

main().catch((error) => {
  console.error(`[ksm] ${formatError(error)}`);
  process.exitCode = 1;
});
