// Run after packaging a bank with tools/strata_review.py. Exercise decoded
// stereo samples on the offline page, including a switch during playback.
const { chromium } = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');

async function test(file) {
    const browser = await chromium.launch({ executablePath: process.env.CHROMIUM, headless: true });
    const server = http.createServer((req, res) => {
        if (req.url !== '/') return res.writeHead(204).end();
        res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
        fs.createReadStream(file).pipe(res);
    });
    try {
        await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
        const url = 'http://127.0.0.1:' + server.address().port + '/';
        const page = await browser.newPage({ viewport: { width: 1300, height: 860 } });
        const errors = [];
        page.on('pageerror', err => errors.push(err.message));
        page.on('request', r => {
            if (/^https?:/.test(r.url()) && r.url() !== url) errors.push('Remote request');
        });
        page.setDefaultTimeout(30000);
        await page.goto(url);
        assert.equal(await page.locator('#list button').count(), 54);
        assert.equal(await page.textContent('h1'), 'Glass Meridian');
        const label = page.locator('.choices').first();
        assert.doesNotMatch(await label.textContent(), /0\.[34]\.0/);
        await page.click('#A');
        await page.waitForFunction(() => nodes && position() > .1);
        const t = await page.evaluate(() => {
            window.first = nodes;
            return position();
        });
        await page.click('#B');
        assert.ok(await page.evaluate(last => side === 'B' && nodes === first && position() >= last, t));
        await page.keyboard.press('Space');
        assert.equal(await page.textContent('#play'), 'Play');
        await page.locator('#seek').evaluate(slider => {
            slider.value = '5.5';
            slider.dispatchEvent(new Event('input'));
        });
        assert.equal(await page.evaluate(() => position()), 5.5);
        await page.keyboard.press('a');
        await page.waitForFunction(() => nodes && side === 'A' && position() > 5.5);
        await page.keyboard.press('b');
        await page.click('#mono');
        await page.click('#loop');
        assert.ok(await page.evaluate(() => nodes.output.channelCount === 1 && nodes.sources.every(s => s.loop)));
        await page.click('#play');
        assert.equal(await page.textContent('#play'), 'Play');
        await page.click('.votes button:first-child');
        await page.click('#stamp');
        assert.match(await page.inputValue('#note'), /^\[B /);
        await page.keyboard.type('Stronger onset');
        await page.click('#reveal');
        assert.match(await label.textContent(), /0\.4\.0/);
        await page.click('#next');
        assert.doesNotMatch(await label.textContent(), /0\.[34]\.0/);
        await page.click('#prev');
        assert.match(await page.inputValue('#note'), /Stronger onset/);
        const [download] = await Promise.all([page.waitForEvent('download'), page.click('#save')]);
        const notes = JSON.parse(fs.readFileSync(await download.path(), 'utf8'));
        assert.equal(notes.length, 54);
        assert.equal(notes[0].vote, 'A');
        assert.ok(notes[0].shown && !notes[1].shown);
        assert.ok(!notes[0].after);
        await page.setViewportSize({ width: 360, height: 780 });
        await page.selectOption('#mobile', { index: 53 });
        assert.equal(await page.textContent('h1'), 'Bowed Soundboard');
        assert.ok(await page.evaluate(() => document.body.scrollWidth <= innerWidth));
        await page.keyboard.press('Tab');
        await page.click('#play');
        await page.waitForFunction(() => nodes && position() > .1);
        await page.click('#next');
        assert.equal(await page.textContent('h1'), 'Glass Meridian');
        assert.ok(await page.evaluate(() => !nodes));
        // Verify every embedded pair is playable and has matching duration.
        const report = await page.evaluate(async () => {
            let min = Infinity, max = 0, peak = 0;
            for (const b of bank) {
                const a = await decode(b.A);
                const c = await decode(b.B);
                if (a.length !== c.length) throw new Error('Unequal length ' + b.name);
                for (const clip of [a, c]) {
                    if (clip.numberOfChannels !== 2) throw new Error('Expected stereo ' + b.name);
                    let loudest = 0;
                    for (const ch of [0, 1]) {
                        for (const s of clip.getChannelData(ch)) loudest = Math.max(loudest, Math.abs(s));
                    }
                    if (!(loudest > .001 && loudest < 1)) throw new Error('Peak ' + b.name);
                    peak = Math.max(peak, loudest);
                    min = Math.min(min, clip.duration);
                    max = Math.max(max, clip.duration);
                }
            }
            return { min, max, peak };
        });
        assert.ok(report.min >= 9.99 && report.max <= 10.06);
        assert.deepEqual(errors, []);
        console.log('Listening room passed, 108 previews', report);
    } finally {
        server.close();
        await browser.close();
    }
}

test(process.argv[2]).catch(error => {
    console.error(error);
    process.exitCode = 1;
});
