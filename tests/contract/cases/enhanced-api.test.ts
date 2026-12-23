import {
  ensureDir,
  readJson,
  writeJson,
  writeText
} from '../../../frontend/src/api/fs';
import { KSM } from '../../../frontend/src/bridge/ksm';
import {
  getJson,
  postJson,
  requestJson
} from '../../../frontend/src/api/http';
import {
  getOrDefault,
  remove as removeStored,
  set as setStored
} from '../../../frontend/src/api/store';

export async function runEnhancedApiCases(): Promise<void> {
  await writeJson({
    path: 'app://data/enhanced.json',
    value: { ok: true, nested: [1, 2] },
    pretty: true
  });
  const json = await readJson<{ ok: boolean; nested: number[] }>({
    path: 'app://data/enhanced.json'
  });
  if (!json.ok || json.nested[1] !== 2) {
    throw new Error('fs.writeJson/readJson did not round-trip JSON.');
  }
  const rootJson = await KSM.fs.readJson<{ ok: boolean }>({
    path: 'app://data/enhanced.json'
  });
  if (!rootJson.ok) {
    throw new Error('KSM.fs.readJson did not use the enhanced method.');
  }
  const created = await ensureDir({ path: 'app://data/enhanced-dir' });
  if (!created.created) {
    throw new Error('fs.ensureDir did not create the directory.');
  }
  const createdAgain = await ensureDir({ path: 'app://data/enhanced-dir' });
  if (createdAgain.created) {
    throw new Error('fs.ensureDir recreated an existing directory.');
  }

  const fallback = await getOrDefault({
    key: 'enhanced-missing',
    defaultValue: 'fallback'
  });
  if (fallback !== 'fallback') {
    throw new Error('store.getOrDefault did not return the default value.');
  }
  const rootFallback = await KSM.store.getOrDefault({
    key: 'enhanced-missing',
    defaultValue: 'root-fallback'
  });
  if (rootFallback !== 'root-fallback') {
    throw new Error('KSM.store.getOrDefault did not return the default value.');
  }
  await setStored({ key: 'enhanced-key', value: { count: 3 } });
  const stored = await getOrDefault({
    key: 'enhanced-key',
    defaultValue: { count: 1 }
  });
  if (stored.count !== 3) {
    throw new Error('store.getOrDefault did not return the stored value.');
  }
  await removeStored({ key: 'enhanced-key' });

  const got = await getJson<{ ok: boolean; method: string }>({
    url: 'https://example.com/json'
  });
  if (got.status !== 200 || got.data.method !== 'GET' || !got.data.ok) {
    throw new Error('http.getJson did not return the JSON payload.');
  }
  const rootGot = await KSM.http.getJson<{ method: string }>({
    url: 'https://example.com/json'
  });
  if (rootGot.data.method !== 'GET') {
    throw new Error('KSM.http.getJson did not use the enhanced method.');
  }
  const posted = await postJson<{
    method: string;
    requestBody: { kind: string; value: { x: number } };
  }>({
    url: 'https://example.com/json',
    value: { x: 1 }
  });
  if (
    posted.data.method !== 'POST' ||
    posted.data.requestBody.kind !== 'json' ||
    posted.data.requestBody.value.x !== 1
  ) {
    throw new Error('http.postJson did not send the JSON body.');
  }
  const custom = await requestJson<{ method: string }>({
    url: 'https://example.com/json',
    method: 'POST',
    body: { kind: 'text', text: 'hello' }
  });
  if (custom.data.method !== 'POST') {
    throw new Error('http.requestJson did not preserve the method.');
  }

  let invalidJsonRejected = false;
  await writeText({
    path: 'app://data/invalid-enhanced.json',
    content: '{invalid'
  });
  try {
    await readJson({
      path: 'app://data/invalid-enhanced.json'
    });
  } catch (error) {
    invalidJsonRejected = error instanceof SyntaxError;
  }
  if (!invalidJsonRejected) {
    throw new Error('fs.readJson did not report invalid JSON.');
  }
}
