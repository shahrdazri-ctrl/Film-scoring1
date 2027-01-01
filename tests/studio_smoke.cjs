// Run with Node and Playwright after building Strata.html. This test uses
// the actual instrument and a private loopback server, no audio mocks.
const { chromium } = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');

const dir = path.resolve(process.argv[2] || 'build');
const html = fs.readFileSync(path.join(dir, 'Strata.html'));
const server = http.createServer((req, res) => {
    if (req.url !== '/') {
        res.writeHead(404);
        res.end();
        return;
    }
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end(html);
});

async function test() {
    const browser = await chromium.launch({
        executablePath: process.env.CHROMIUM || undefined,
        headless: true,
    });
    try {
        const page = await browser.newPage({ viewport: { width: 1366, height: 768 } });
        const errors = [];
        page.on('pageerror', (error) => errors.push(error.message));
        page.on('console', (m) => {
            if (m.type() === 'error') errors.push(m.text());
        });
        page.setDefaultTimeout(8000);
        const button = (name) => page.getByRole('button', { name, exact: true });
        const click = (id) => page.locator('#' + id).click();
        const download = async (name, file) => {
            const [event] = await Promise.all([
                page.waitForEvent('download'),
                page.locator('#modal').getByRole('button', { name, exact: true }).click(),
            ]);
            await event.saveAs(path.join(dir, file));
        };
        await page.goto('http://127.0.0.1:' + server.address().port + '/');
        assert.equal(await page.locator('.row').count(), 48);
        assert.equal(await page.locator('.dial').count(), 7);
        assert.ok(await page.evaluate(() => {
            const snapshot = ['STRATA 1', 'Name=Old session',
                ...params.slice(0, 96).map((p) => p.key + '=' + p.init)].join('\n');
            const restored = decodePatch(snapshot);
            return restored.values.length === 108 && restored.values[byKey.Friction.index] === 0 &&
                restored.values[byKey.Early.index] === 0.5;
        }));
        assert.ok(await page.evaluate(() => document.body.scrollHeight <= innerHeight));
        await click('audition');
        await page.waitForFunction(
            () => document.querySelector('#engine.ready') && document.querySelector('.played'),
        );
        await page.waitForFunction(() => !document.querySelector('#db').textContent.includes('∞'));
        await click('panic');
        await page.locator('#search').fill('relay');
        assert.equal(await page.locator('.row').count(), 1);
        await page.locator('.row button').first().click();
        assert.equal(await page.textContent('#name'), 'Relay Runner');
        await click('heart');
        await page.locator('#search').fill('');
        await click('favorites');
        assert.equal(await page.locator('.row').count(), 1);
        await click('favorites');
        await click('panic');

        const read = () => page.locator('.dial').first().getAttribute('aria-valuenow');
        const initial = await read();
        const dial = await page.locator('.dial').first().boundingBox();
        await page.mouse.move(dial.x + 30, dial.y + 42);
        await page.mouse.down();
        await page.mouse.move(dial.x + 30, dial.y - 10, { steps: 10 });
        await page.mouse.up();
        const edited = await read();
        assert.notEqual(edited, initial);
        await click('undo');
        assert.equal(await read(), initial);
        await click('redo');
        assert.equal(await read(), edited);
        await click('slotB');
        assert.equal(await read(), initial);
        await click('slotA');
        assert.equal(await read(), edited);
        await click('copy');
        await click('slotB');
        assert.equal(await read(), edited);
        await click('slotA');
        for (const name of ['Body', 'Acoustic', 'Ensemble', 'Kinetic', 'Grains', 'Effects', 'Setup', 'Modulation']) {
            await button(name).click();
            assert.ok((await page.locator('#editor .control').count()) >= 6);
        }
        await button('Setup').click();
        await page.locator('#pLegato').selectOption({ label: 'Both' });
        await button('Grains').click();
        await page.locator('#pInterval').selectOption({ label: 'Octaves' });
        await page.locator('#pGrainMix').press('End');
        await page.locator('#pGrainMix').click({ position: { x: 38, y: 8 } });
        await button('Modulation').click();
        await page.locator('#pSourceA').selectOption({ label: 'Steps' });
        await page
            .locator('.step')
            .first()
            .click({ position: { x: 2, y: 15 } });
        await click('save');
        await page.getByLabel('Patch name').fill('Smoke Test');
        await download('Download .strata', 'smoke.strata');
        await button('Save to library').click();
        assert.equal(await page.textContent('#name'), 'Smoke Test');
        await page.reload();
        await page.locator('#role').selectOption('User');
        assert.equal(await page.locator('.row').count(), 1);
        await page.locator('#file').setInputFiles(path.join(dir, 'smoke.strata'));
        await page.waitForFunction(() => document.querySelector('#name').textContent === 'Smoke Test');
        assert.equal(await read(), edited);

        const macro = page.locator('.dial').first();
        await macro.click({ button: 'right' });
        await page.getByLabel('MIDI controller number').selectOption('25');
        await button('Apply').click();
        await click('record');
        await page.waitForSelector('#record.active');
        await page.evaluate(() => {
            midi(248);
            midi(254);
            midi(250);
            midi(240, 118, 126);
            midi(208, 74);
        });
        await page.keyboard.down('a');
        await page.waitForSelector('#key48.played');
        await page.keyboard.down('Space');
        await page.keyboard.up('a');
        await page.waitForSelector('#hold.on');
        await page.waitForTimeout(225);
        await page.evaluate(() => midi(176, 25, 31));
        assert.equal(await read(), '24');
        await page.waitForTimeout(225);
        await page.keyboard.up('Space');
        await page.waitForTimeout(200);
        // Release must close overlapping notes even if the keys were still
        // physically down at the end of the capture.
        await page.evaluate(() => {
            midi(144, 60, 40);
            midi(144, 60, 55);
        });
        await page.waitForTimeout(80);
        await click('record');
        await page.evaluate(() => {
            midi(128, 60, 0);
            midi(128, 60, 0);
        });
        await page.waitForFunction(() => document.querySelector('audio')?.duration > 0);
        await page.locator('audio').evaluate((player) => player.play());
        await page.waitForFunction(() => document.querySelector('audio')?.currentTime > 0);
        await download('24-bit WAV', 'smoke.wav');
        await download('MIDI', 'smoke.mid');
        const wav = fs.readFileSync(path.join(dir, 'smoke.wav'));
        assert.equal(wav.toString('ascii', 0, 4), 'RIFF');
        assert.equal(wav.readUInt16LE(34), 24);
        assert.equal(wav.readUInt32LE(24), 48000);
        assert.equal(wav.readUInt32LE(40) + 44, wav.length);
        assert.ok(wav.length > 100000);
        let peak = 0;
        for (let i = 44; i < wav.length; i += 3) peak = Math.max(peak, Math.abs(wav.readIntLE(i, 3)));
        assert.ok(peak > 50000 && peak < 8388607);
        const midi = fs.readFileSync(path.join(dir, 'smoke.mid'));
        assert.equal(midi.toString('ascii', 0, 4), 'MThd');
        assert.ok(midi.includes(Buffer.from([208, 74])));
        assert.ok(midi.includes(Buffer.from([176, 99, 83, 0, 176, 98, 0, 0, 176, 6, 31, 0, 176, 38, 31])));
        assert.ok(!midi.includes(Buffer.from([240, 118, 126])));
        assert.ok(midi.includes(Buffer.from([144, 48, 93])));
        assert.ok(midi.includes(Buffer.from([128, 48, 0])));
        assert.ok(midi.includes(Buffer.from([128, 60, 0, 0, 128, 60, 0])));
        assert.equal(midi.readUInt32BE(18) + 22, midi.length);
        await click('close');
        await page.setViewportSize({ width: 390, height: 844 });
        await click('browse');
        await page.locator('#role').selectOption('Effects');
        await page.locator('.row button').first().click();
        await click('panic');
        assert.equal(await page.textContent('#name'), 'Hide and Ash');
        assert.ok(await page.evaluate(() => document.body.scrollWidth <= innerWidth));
        assert.deepEqual(errors, []);
        console.log(
            'Studio passed. Audio, library, editing, recall, WAV, MIDI, mobile. Peak',
            20 * Math.log10(peak / 8388608),
            'dBFS',
        );
    } finally {
        await browser.close();
    }
}

server.listen(0, '127.0.0.1', () =>
    test()
        .catch((e) => {
            console.error(e);
            process.exitCode = 1;
        })
        .finally(() => server.close()),
);
