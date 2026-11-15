// Run against a fresh desktop simulator. Checks real LAN-style HTTP restrictions.
// Запускать на свежем симуляторе: проверяет ограничения обычного HTTP в браузере.
const assert = require('node:assert/strict');
const {chromium} = require(process.env.PLAYWRIGHT_MODULE || 'playwright');

(async () => {
  const browser = await chromium.launch({
    executablePath: process.env.CHROMIUM_EXECUTABLE || '/usr/bin/chromium',
    headless: true,
    args: ['--no-sandbox', '--no-proxy-server', '--host-resolver-rules=MAP usc-http.test 127.0.0.1'],
  });
  try {
    const page = await browser.newPage(), errors = [], requests = [];
    page.on('pageerror', e => errors.push(e.message));
    page.on('request', r => {
      if (r.url().endsWith('/api/v1/command')) requests.push(r.postDataJSON());
    });
    await page.goto(process.env.USC_PREVIEW_URL || 'http://usc-http.test:8080');
    await page.waitForFunction(() => document.querySelectorAll('.card').length === 2);
    const api = path => page.evaluate(async path => (await fetch('/api/v1/' + path)).json(), path);
    const state = await api('state');
    assert(state.devices.length === 2 && state.devices.every(d => d.simulated),
      'Use an isolated simulation-only instance / Используйте отдельный симулятор');
    const secure = process.env.USC_EXPECT_SECURE === '1';
    assert.equal(await page.evaluate(() => isSecureContext), secure);
    assert.equal(await page.evaluate(() => typeof crypto.randomUUID), secure ? 'function' : 'undefined');

    await page.locator('[data-tab="layout"]').click();
    const original = await api('config'), count = original.layout.pages[0].widgets.length;
    await page.locator('#widgetType').selectOption('rotator.compact');
    await page.locator('#addWidget').click();
    assert.equal(await page.locator('#field .tile').count(), count + 1,
      `Add widget failed / Виджет не добавлен: ${errors.join('; ')}`);
    assert.deepEqual(errors, []);
    const firstId = await page.locator('#field .tile.selected').getAttribute('data-id');

    await page.locator('#addPage').click();
    assert.equal(await page.locator('#page option').count(), original.layout.pages.length + 1);
    await page.locator('#widgetType').selectOption('rotator.full');
    await page.locator('#addWidget').click();
    const secondId = await page.locator('#field .tile.selected').getAttribute('data-id');
    await page.locator('#addWidget').click();
    assert.equal(await page.locator('#field .tile').count(), 1);
    assert.equal(await page.locator('#notice').textContent(), 'No free space');

    await page.locator('#language').selectOption('ru');
    await page.locator('#widgetDevice').selectOption('tuner');
    await page.locator('#widgetType').selectOption('tuner.compact');
    await page.locator('#addWidget').click();
    assert.equal(await page.locator('#field .tile').count(), 2);
    const thirdId = await page.locator('#field .tile.selected').getAttribute('data-id');
    await page.locator('#stage').click();
    await page.waitForFunction(() => document.querySelector('#notice').textContent.includes('Пробная конфигурация применена'));
    await page.locator('#confirm').click();
    await page.waitForFunction(() => document.querySelector('#notice').textContent === 'Конфигурация сохранена');
    const saved = await api('config'), addedPage = saved.layout.pages.at(-1);
    assert(saved.layout.pages[0].widgets.some(w => w.id === firstId));
    assert.deepEqual(addedPage.widgets.map(w => w.id), [secondId, thirdId]);
    assert.equal(addedPage.widgets[1].device, 'tuner');
    const ids = [firstId, addedPage.id, secondId, thirdId];
    await page.reload();
    await page.waitForFunction(() => document.querySelectorAll('.card').length === 2);
    assert.deepEqual((await api('config')).layout, saved.layout);
    for (let i = 0; i < 2; i++) {
      const response = page.waitForResponse(r => r.url().endsWith('/api/v1/command') && r.request().method() === 'POST');
      await page.getByRole('button', {name: 'STOP', exact: true}).click();
      assert.equal((await (await response).json()).result, 'success');
      await page.waitForFunction(() => document.querySelector('#notice').textContent === 'rotor: success');
    }
    assert.equal(requests.length, 2);
    assert(requests.every(r => r.op === 'stop' && typeof r.epoch === 'string'));
    ids.push(...requests.map(r => r.request));
    for (const id of ids) assert.match(id, /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/);
    assert.equal(new Set(ids).size, ids.length);
    assert.deepEqual(errors, []);
    console.log(JSON.stringify({passed: true, secure, checks: [
      'add widget / добавление виджета', 'add page / добавление страницы',
      'no-space guard / проверка свободного места', 'trial and confirm / применение и сохранение',
      'reload persistence / сохранение после обновления', 'STOP request IDs / идентификаторы команд STOP',
    ]}));
  } finally {
    await browser.close();
  }
})().catch(e => { console.error(e); process.exitCode = 1; });
