const $ = (id) => document.getElementById(id);
const el = (type, cls, text) => {
    const node = document.createElement(type);
    if (cls) node.className = cls;
    if (text != null) node.textContent = text;
    return node;
};
const symbols = {
    play: 'M6 4L19 12L6 20Z',
    stop: 'M5 5h14v14H5z',
    heart: 'M12 21C5 16 2 12 2 8a5.3 5.3 0 0 1 10-2 5.3 5.3 0 0 1 10 2c0 4-3 8-10 13z',
    left: 'M15 5l-7 7 7 7',
    right: 'M9 5l7 7-7 7',
    search: 'M17 10a7 7 0 1 1-14 0a7 7 0 1 1 14 0M15 15l6 6',
    undo: 'M8 5L3 10l5 5M3 10h12a5 5 0 1 1 0 10h-3',
    redo: 'M16 5l5 5-5 5m5-5H9a5 5 0 1 0 0 10h3',
    upload: 'M4 15v5h16v-5M12 15V3M7 8l5-5 5 5',
    save: 'M3 3h14l4 4v14H3ZM7 3v6h9V3M7 21v-8h10v8',
    list: 'M3 5h18M3 12h18M3 19h18',
    panic: 'M3 9h4l5-5v16l-5-5H3zM16 10l5 5m0-5-5 5',
    help: 'M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0M9 9a3 3 0 0 1 6 0c0 2.5-3 2.5-3 5M12 17v.3',
    midi: 'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M7 13h.2M8 9h.2M12 7h.2M16 9h.2M17 13h.2M12 21v-3',
    Keys: 'M2 5h20v14H2ZM8.5 5v14m7-14v14M7 5v8h3V5m4 0v8h3V5',
    Strings: 'M5 20L15 4M10 20L20 4M1 16h20M4 9h19',
    Brass: 'M3 10h10l7-5v14l-7-5H3zM7 7v3m3-3v3M4 14v3h8v-3',
    Voices: 'M4 16V8m4 11V5m4 17V2m4 16V6m4 9V9',
    Textures: 'M1 9q5-6 11 0t11 0M1 14q5-6 11 0t11 0M1 19q5-6 11 0t11 0',
    Pulses: 'M1 16h4V6h5v10h5V6h5v10h3',
    Bass: 'M2 12q4-14 10 0t10 0',
    Effects: 'M2 12h4l2-9 4 18 3-15 2 10 2-4h3',
    User: 'M4 3h16v18l-8-5-8 5z',
};
function icon(key, size = 16) {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    const path = document.createElementNS(svg.namespaceURI, 'path');
    for (const [name, value] of Object.entries({
        viewBox: '0 0 24 24',
        width: size,
        height: size,
        stroke: 'currentColor',
        'stroke-width': size > 17 ? 1.5 : 1.8,
        'stroke-linecap': 'round',
        'stroke-linejoin': 'round',
        fill: ['stop', 'play'].includes(key) ? 'currentColor' : 'none',
        'aria-hidden': true,
        class: key,
    }))
        svg.setAttribute(name, value);
    path.setAttribute('d', symbols[key] || symbols.User);
    svg.append(path);
    return svg;
}
document.querySelectorAll('[data-icon]').forEach((i) => i.append(icon(i.dataset.icon)));
const clamp = (x, lo = 0, hi = 1) => Math.min(hi, Math.max(lo, x));
const pad = (n) => String(n).padStart(2, '0');
let toastTimer;
function toast(message) {
    $('toast').textContent = message;
    $('toast').hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => ($('toast').hidden = true), 3400);
}

// A seeded landscape for each timbre family. All elevations, grain and light
// are generated locally. Resize or select a patch to redraw it.
function drawTerrain() {
    const canvas = $('terrain');
    const rect = canvas.getBoundingClientRect();
    const dpr = Math.min(2, devicePixelRatio);
    const w = (canvas.width = Math.round(rect.width * dpr));
    const h = (canvas.height = Math.round(rect.height * dpr));
    if (!w || !h) return;
    const c = canvas.getContext('2d', { alpha: false, willReadFrequently: true });
    const palettes = {
        Strings: ['#162333', '#759896', '#f9d39b', '#405659', '#101822'],
        Brass: ['#201b2d', '#995b55', '#ffbe68', '#774442', '#161720'],
        Voices: ['#23253c', '#77799b', '#ffcfbd', '#535370', '#131826'],
        Textures: ['#101e28', '#568888', '#fbd4a0', '#486774', '#0b1724'],
        Pulses: ['#1b2230', '#85666a', '#f59966', '#593c4a', '#101322'],
        Bass: ['#181c31', '#595a83', '#e1a99d', '#434766', '#101522'],
        Effects: ['#211a29', '#95494a', '#ffa96c', '#71323f', '#140f1b'],
        Keys: ['#182232', '#866f6d', '#ffcb91', '#745454', '#101922'],
    };
    const palette = palettes[current.role] || palettes.Keys;
    const index = Math.max(0, library.presets.indexOf(current));
    let seed = 4135 + index * 177;
    const random = () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
    const sx = w * ((rect.width < 620 ? 0.83 : 0.735) + 0.035 * Math.sin(index)),
        sy = h * (rect.width < 620 ? 0.415 : 0.49);
    const sky = c.createLinearGradient(0, 0, 0, h);
    sky.addColorStop(0, palette[0]);
    sky.addColorStop(0.35, palette[1]);
    sky.addColorStop(0.64, palette[2]);
    sky.addColorStop(1, palette[4]);
    c.fillStyle = sky;
    c.fillRect(0, 0, w, h);
    const glow = c.createRadialGradient(sx, sy, 0, sx, sy, w * 0.38);
    glow.addColorStop(0, '#fff7c5');
    glow.addColorStop(0.18, palette[2] + 'ce');
    glow.addColorStop(0.65, palette[1] + '22');
    glow.addColorStop(1, palette[0] + '55');
    c.fillStyle = glow;
    c.fillRect(0, 0, w, h);
    for (let j = 0; j < 230; ++j) {
        c.fillStyle = 'rgba(255,234,206,' + random() * 0.2 + ')';
        c.fillRect(random() * w, random() * h * 0.4, dpr, dpr);
    }
    const sun = h * 0.123;
    c.fillStyle = '#fff4ca';
    c.beginPath();
    c.arc(sx, sy, sun, 0, Math.PI * 2);
    c.fill();
    // Light horizontal cirrus bands.
    for (let j = 0; j < 95; ++j) {
        const x = random() * w,
            y = h * (0.12 + random() * 0.4);
        const cloud = c.createLinearGradient(x, y, x + 0.23 * w, y);
        cloud.addColorStop(0, 'transparent');
        cloud.addColorStop(0.5, '#ffdcbf16');
        cloud.addColorStop(1, 'transparent');
        c.fillStyle = cloud;
        c.fillRect(x, y, w * 0.23, random() * h * 0.009);
    }
    // Midpoint displacement at several scales produces distinct contiguous
    // ridges. Add hatching along the lee slope of each near mountain.
    for (let j = 0; j < 11; ++j) {
        const v = j / 10;
        const ridge = new Float32Array(w + 1);
        const offset = random() * 6;
        for (let scale = w * 0.155; scale > 1; scale *= 0.487) {
            let a = random() - 0.5,
                b = random() - 0.5,
                start = 0;
            const amplitude = Math.pow(scale / w, 0.77) * 0.79;
            for (let x = 0; x <= w; ++x) {
                if (x - start >= scale) {
                    start += scale;
                    a = b;
                    b = random() - 0.5;
                }
                ridge[x] += (a + ((b - a) * (x - start)) / scale) * amplitude;
            }
        }
        const g = c.createLinearGradient(0, h * (0.25 + v * 0.46), 0, h * (0.67 + v * 0.36));
        g.addColorStop(0, j < 3 ? palette[3] : palette[4]);
        g.addColorStop(1, j < 6 ? palette[1] : palette[4]);
        c.globalAlpha = 0.29 + v * 0.71;
        c.fillStyle = g;
        c.beginPath();
        c.moveTo(0, h);
        for (let x = 0; x <= w; ++x) {
            const u = (x - sx) / w;
            const valley = Math.abs(u + 0.035 * Math.sin(2 * j)) * (0.77 + v * 0.2);
            const y = 0.56 + 0.47 * v - valley + 0.042 * Math.sin(23 * u + offset) + ridge[x];
            ridge[x] = y * h;
            c.lineTo(x, ridge[x]);
        }
        c.lineTo(w, h);
        c.closePath();
        c.fill();
        c.globalAlpha = 1;
        if (j > 2) {
            c.strokeStyle = 'rgba(255,209,164,' + 0.024 * (1 - v) + ')';
            c.beginPath();
            for (let x = 0; x < w; x += 2) {
                const d = x < sx ? -1 : 1;
                if ((ridge[x + 1] - ridge[x]) * d > 0) continue;
                c.moveTo(x, ridge[x]);
                c.lineTo(x + d * random() * h * 0.25, ridge[x] + random() * h * 0.23);
            }
            c.stroke();
        }
    }
    const haze = c.createRadialGradient(sx, sy, 0, sx, sy, w * 0.3);
    haze.addColorStop(0, '#ffdeb533');
    haze.addColorStop(0.55, '#f1a5810c');
    haze.addColorStop(1, '#00000000');
    c.fillStyle = haze;
    c.fillRect(0, 0, w, h);
    const data = c.getImageData(0, 0, w, h);
    for (let i = 0; i < data.data.length; i += 4) {
        const grain = (random() + random() - 1) * 13;
        for (let k = 0; k < 3; k++) data.data[i + k] += grain;
    }
    c.putImageData(data, 0, 0);
}

const params = library.params;
const byKey = Object.fromEntries(
    params.map((p, i) => {
        p.index = i;
        p.menu = p.choices ? p.choices.split('|') : [];
        return [p.key, p];
    }),
);
let current = library.presets[0],
    values = current.values.slice();
let slot = 0,
    slots = [null, null],
    history = [],
    future = [],
    starredOnly = false;
const read = (key, fallback) => {
    try {
        return JSON.parse(localStorage.getItem('strata.' + key)) ?? fallback;
    } catch {
        return fallback;
    }
};
function store(key, value) {
    try {
        localStorage.setItem('strata.' + key, JSON.stringify(value));
        return true;
    } catch {
        toast('Storage unavailable. Save a patch file to keep this sound.');
        return false;
    }
}
const favourites = new Set(read('hearts', []));
const legacyCount = 96;
let userBank = read('patches', []).map((p) => {
    if (Array.isArray(p?.values) && p.values.length === legacyCount)
        p.values.push(...params.slice(legacyCount).map((control) => control.init));
    return p;
}).filter(
    (p) => Array.isArray(p?.values) && p.values.length === params.length,
);
let shown = [];
const controls = new Map();
const assignments = new Map();
const availableCC = (n) =>
    Number.isInteger(n) &&
    n > 0 &&
    n < 120 &&
    ![1, 6, 7, 10, 11, 32, 38, 64, 69, 74, 91, 96, 97, 98, 99, 100, 101].includes(n);
for (const [cc, key] of Object.entries(read('mapping', {}))) {
    if (availableCC(+cc) && Object.hasOwn(byKey, key)) assignments.set(+cc, key);
}
let learning = null,
    lastMove = 0,
    lastCC = -1;
const assignedCC = (key) => [...assignments].find(([, name]) => name === key)?.[0];
const panelNames = {
    Play: 'Perform',
    Body: 'Body',
    Acoustic: 'Acoustic',
    Ensemble: 'Ensemble',
    Kinetic: 'Kinetic',
    Grains: 'Grains',
    Effects: 'Effects',
    Motion: 'Modulation',
    Setup: 'Setup',
};
let panel = 'Play';
const pressed = (node, v) => {
    node.classList.toggle('on', v);
    node.setAttribute('aria-pressed', v);
};
const different = (a, b) => a.some((v, i) => Math.abs(v - b[i]) > 0.000001);

function saveHistory() {
    if (!history.length || different(history.at(-1), values)) {
        history.push(values.slice());
        if (history.length > 80) history.shift();
        future = [];
    }
    updates();
}
function updates() {
    $('undo').disabled = !history.length;
    $('redo').disabled = !future.length;
    $('edited').hidden = !different(values, current.values);
    $('copy').textContent = slot === 0 ? 'A → B' : 'B → A';
    pressed($('slotA'), slot === 0);
    pressed($('slotB'), slot === 1);
}
function replaceValues(next) {
    values = next.slice();
    for (const update of controls.values()) update();
    send({ type: 'patch', values });
    updates();
}
function restore(from, to) {
    if (!from.length) return;
    to.push(values.slice());
    replaceValues(from.pop());
}
$('undo').onclick = () => restore(history, future);
$('redo').onclick = () => restore(future, history);
for (const [i, key] of ['slotA', 'slotB'].entries())
    $(key).onclick = () => {
        if (slot === i) return;
        slots[slot] = values.slice();
        slot = i;
        const other = slots[slot] || current.values;
        if (different(values, other)) saveHistory();
        replaceValues(other);
        toast('Snapshot ' + key.at(-1));
    };

$('copy').onclick = () => {
    slots[1 - slot] = values.slice();
    toast('Copied to snapshot ' + (slot ? 'A' : 'B'));
};
const favouriteId = (p) => (p.role === 'User' ? 'user:' + p.name : p.name);
function favourite(p) {
    if (favourites.has(favouriteId(p))) favourites.delete(favouriteId(p));
    else favourites.add(favouriteId(p));
    store('hearts', [...favourites]);
    renderBank();
}
$('heart').onclick = () => favourite(current);
$('favorites').onclick = () => {
    starredOnly = !starredOnly;
    renderBank();
};
for (const label of ['All sounds', ...new Set(library.presets.map((p) => p.role)), 'User'])
    $('role').add(new Option(label, label));
$('role').onchange = $('search').oninput = () => {
    renderBank();
    $('bank').scrollTop = 0;
};

function renderBank(reveal = false) {
    pressed($('favorites'), starredOnly);
    pressed($('heart'), favourites.has(favouriteId(current)));
    const term = $('search').value.trim().toLowerCase(),
        role = $('role').value;
    shown = [...userBank, ...library.presets].filter(
        (p) =>
            (role === 'All sounds' || role === p.role) &&
            (!starredOnly || favourites.has(favouriteId(p))) &&
            (p.name + ' ' + p.role + ' ' + p.description).toLowerCase().includes(term),
    );
    $('count').textContent = shown.length;
    $('bank').replaceChildren();
    for (const p of shown) {
        const row = el('div', 'row' + (p === current ? ' selected' : ''));
        const select = el('button');
        select.title = p.description;
        select.setAttribute('aria-pressed', p === current);
        const sound = icon(p.role, 18);
        sound.classList.add('sound');
        const cell = el('span');
        cell.append(el('b', '', p.name), el('small', '', p.role));
        select.append(sound, cell);
        select.onclick = () => {
            choose(p, true);
            $('library').classList.remove('show');
        };
        const heart = el('button', 'plain');
        heart.setAttribute('aria-label', 'Favourite ' + p.name);
        pressed(heart, favourites.has(favouriteId(p)));
        heart.append(icon('heart', 14));
        heart.onclick = () => favourite(p);
        row.append(select, heart);
        $('bank').append(row);
    }
    if (!shown.length)
        $('bank').append(el('p', '', starredOnly ? 'No favourites in this view.' : 'No matching sounds.'));
    $('prev').disabled = $('next').disabled = shown.length === 0;
    if (reveal) $('bank').querySelector('.selected')?.scrollIntoView({ block: 'nearest' });
}
function hop(dir) {
    if (!shown.length) return;
    let i = shown.indexOf(current);
    choose(shown[i < 0 ? 0 : (i + dir + shown.length) % shown.length], true);
    renderBank(true);
}
$('prev').onclick = () => hop(-1);
$('next').onclick = () => hop(1);
$('browse').onclick = () => $('library').classList.add('show');
document.addEventListener('pointerdown', (e) => {
    if (!$('library').contains(e.target)) $('library').classList.remove('show');
});
function choose(p, listen = false) {
    // Let tails ring through live edits. During library browsing, retire the
    // old engine smoothly so long reverb and frozen tape cannot mask a patch.
    if (!capturing && current !== p) send({ type: 'retire' });
    stop();
    slot = 0;
    slots = [null, null];
    history = [];
    future = [];
    current = p;
    $('category').textContent = p.role;
    $('serial').textContent =
        p.role === 'User' ? 'Custom' : pad(library.presets.indexOf(p) + 1) + ' / ' + library.presets.length;
    $('name').textContent = p.name;
    $('description').textContent = p.description;
    replaceValues(p.values);
    drawTerrain();
    renderBank();
    if (listen) audition();
}

function display(p, x) {
    if (p.menu.length) return p.menu[Math.round(x * (p.menu.length - 1))];
    switch (p.key) {
        case 'GrainLength':
            return Math.round(35 + 455 * x * x) + ' ms';
        case 'Lookback':
            return Math.round(5 + 1250 * x * x) + ' ms';
        case 'Scatter':
            return Math.round(860 * x * x) + ' ms';
        case 'Glide':
            return Math.round(900 * x * x) + ' ms';
        case 'Pan':
            return Math.abs(x - 0.5) < 0.005
                ? 'C'
                : Math.round(Math.abs(2 * x - 1) * 100) + (x < 0.5 ? ' L' : ' R');
        case 'Master':
            return (x > 0 ? (20 * Math.log10(2 * x * x)).toFixed(1) : '−∞') + ' dB';
        case 'DepthA':
        case 'DepthB':
            return Math.round(200 * x - 100) + '%';
        case 'Predelay':
            return Math.round(x * 100) + ' ms';
        case 'Length':
            return Number(Math.pow(16, x).toFixed(1)) + ' beats';
        case 'Cutoff':
            return x >= 0.999 ? 'Open' : Math.round(40 * Math.pow(500, x)) + ' Hz';
        case 'Decay':
            return (0.55 * Math.pow(20, x)).toFixed(2) + ' s';
        case 'Sweep':
            return x === 0.5 ? 'Hold' : (x > 0.5 ? 'Lift ' : 'Drop ') + Math.round(Math.abs(x - 0.5) * 200);
        case 'Rise':
            return Math.round(2 + 3000 * x * x) + ' ms';
        case 'Fall':
            return Math.round(50 + 6000 * x * x) + ' ms';
        default:
            return Math.round(100 * x) + '%';
    }
}
function change(p, x, transmit = true) {
    if (!Number.isFinite(x)) return;
    const n = p.menu.length - 1;
    values[p.index] = n > 0 ? Math.round(clamp(x) * n) / n : clamp(x);
    controls.get(p.key)?.();
    if (p.key === 'Master') $('tip').textContent = 'Output level · ' + display(p, values[p.index]);
    if (transmit) send({ type: 'set', id: p.index, value: values[p.index] });
    updates();
}
function gesture(elem, p, absolute = false) {
    elem.tabIndex = 0;
    elem.setAttribute('role', 'slider');
    elem.setAttribute('aria-label', p.name);
    elem.setAttribute('aria-valuemin', 0);
    elem.setAttribute('aria-valuemax', 100);
    elem.onpointerdown = (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        elem.focus({ preventScroll: true });
        const start = e.clientY,
            initial = values[p.index],
            bounds = elem.getBoundingClientRect();
        elem.setPointerCapture(e.pointerId);
        let edited = false;
        const move = (event) => {
            if (!edited) {
                saveHistory();
                edited = true;
            }
            const x = absolute
                ? 1 - (event.clientY - bounds.top) / bounds.height
                : initial + (start - event.clientY) / (event.shiftKey ? 900 : 145);
            change(p, Math.round(clamp(x) * 1000) / 1000);
        };
        if (absolute) move(e);
        elem.onpointermove = move;
        elem.onlostpointercapture = () => {
            elem.onpointermove = null;
        };
    };
    elem.onkeydown = (e) => {
        const delta = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[e.key];
        if (!delta && !['Home', 'End'].includes(e.key)) return;
        e.preventDefault();
        saveHistory();
        change(p, delta ? values[p.index] + delta * (e.shiftKey ? 0.001 : 0.01) : Number(e.key === 'End'));
    };
}
function control(p, type = 'fader') {
    const node = el('div', 'control ' + type),
        label = el('label', '', p.name),
        output = el('output');
    const read = () => values[p.index];
    node.title = p.help;
    node.dataset.key = p.key;
    node.oncontextmenu = (e) => {
        e.preventDefault();
        learn(p);
    };
    node.onmouseenter = () => {
        const cc = assignedCC(p.key);
        $('tip').textContent = (cc ? 'CC' + cc + ' · ' : '') + p.help + ' Right-click for MIDI.';
    };
    node.onmouseleave = () => {
        $('tip').textContent = 'Play with the computer keys A–K or connect a MIDI keyboard.';
    };
    node.ondblclick = (e) => {
        e.preventDefault();
        saveHistory();
        change(p, current.values[p.index]);
    };
    let paint;
    if (type === 'knob') {
        const dial = el('div', 'dial');
        const ticks = Array.from(
            { length: 29 },
            (_, i) =>
                '<path d="M50 2v' +
                (i % 7 === 0 ? 6 : 3) +
                '" transform="rotate(' +
                (i * 10 - 140) +
                ' 50 50)"/>',
        ).join('');
        dial.innerHTML =
            '<svg viewBox="0 0 100 100" fill="none"><g stroke="#68707b" stroke-width="1">' +
            ticks +
            '</g><g transform="rotate(130 50 50)" stroke-width="3" stroke-linecap="round">' +
            '<circle cx="50" cy="50" r="36" stroke="#0b0e14" pathLength="360" stroke-dasharray="280 360"/>' +
            '<circle cx="50" cy="50" r="36" stroke="var(--accent)" pathLength="360"/></g></svg><i class="pointer"></i>';
        const pointer = dial.lastChild,
            arc = dial.querySelector('circle:last-child');
        gesture(dial, p);
        node.append(dial, label, output);
        paint = (x) => {
            pointer.style.transform = 'rotate(' + (280 * x - 140) + 'deg)';
            arc.setAttribute('stroke-dasharray', 280 * x + ' 360');
            dial.setAttribute('aria-valuenow', Math.round(x * 100));
            dial.setAttribute('aria-valuetext', display(p, x));
        };
    } else if (type === 'pattern') {
        node.className = 'step';
        const bar = el('b');
        node.append(bar, el('span', '', p.key.slice(4)));
        gesture(node, p, true);
        paint = (x) => {
            bar.style.top = Math.min(50, 100 - 100 * x) + '%';
            bar.style.height = Math.max(2, Math.abs(100 * x - 50)) + '%';
            bar.style.opacity = x > 0.5 ? 1 : 0.5;
            node.setAttribute('aria-valuenow', Math.round(x * 100));
        };
    } else {
        const input = el(p.menu.length ? 'select' : 'input');
        input.id = 'p' + p.key;
        input.setAttribute('aria-label', p.name);
        label.htmlFor = input.id;
        node.append(label);
        if (p.menu.length) {
            p.menu.forEach((name, i) => input.add(new Option(name, i)));
            input.onchange = () => {
                saveHistory();
                change(p, +input.value / (p.menu.length - 1));
            };
            paint = (x) => (input.selectedIndex = Math.round(x * (p.menu.length - 1)));
        } else {
            node.append(output);
            input.type = 'range';
            input.min = 0;
            input.max = 1000;
            input.step = 1;
            input.onpointerdown = () => saveHistory();
            input.onkeydown = (e) => {
                if (!e.repeat) saveHistory();
            };
            input.oninput = () => change(p, +input.value / 1000);
            paint = (x) => {
                input.value = Math.round(x * 1000);
                input.style.setProperty('--fill', 100 * x + '%');
                input.setAttribute('aria-valuetext', display(p, x));
                node.classList.toggle('muted', x === 0);
                if (p.group === 'Mix') {
                    const remembered = +node.dataset.last || current.values[p.index] || 0.7;
                    label.title = x > 0 ? 'Mute layer' : 'Enable layer';
                    label.onclick = (e) => {
                        e.preventDefault();
                        saveHistory();
                        if (x > 0) node.dataset.last = x;
                        change(p, x > 0 ? 0 : remembered);
                    };
                }
            };
        }
        node.append(input);
    }
    const update = () => {
        paint(read());
        output.textContent = display(p, read());
    };
    controls.set(p.key, update);
    update();
    return node;
}
function page(group) {
    panel = group;
    for (const tab of $('tabs').children) tab.setAttribute('aria-pressed', tab.dataset.group === group);
    for (const key of controls.keys())
        if (byKey[key].group !== 'Mix' && key !== 'Master') controls.delete(key);
    const dials = el('div', 'dials' + (panel === 'Play' ? '' : ' dense'));
    const entries = params.filter((p) => p.group === group);
    if (panel === 'Motion') {
        dials.className = 'modulation';
        for (const suffix of ['A', 'B']) {
            const row = el('div', 'routing');
            row.append(el('span', 'route-name', suffix));
            for (const key of ['Source', 'Speed', 'Target', 'Depth'])
                row.append(control(byKey[key + suffix]));
            dials.append(row);
        }
        const steps = el('div', 'stepgrid');
        for (const p of params.filter((p) => p.group === 'Steps')) steps.append(control(p, 'pattern'));
        dials.append(steps);
        $('tip').textContent = 'Choose Steps as a source and offset Depth from centre to use the pattern.';
    } else {
        if (group === 'Setup') entries.push(byKey.Pan, byKey.Expression);
        for (const p of entries) dials.append(control(p, group === 'Play' ? 'knob' : 'fader'));
    }
    $('editor').replaceChildren(dials);
}

// Audio is unlocked by a performer gesture. The event queue also retains
// key-ups during the first module compilation, so a quick tap cannot stick.
let context,
    node,
    initializing,
    queued = [],
    bpm = 96,
    sequence = 0,
    playing = false;
let take = null,
    capturing = false,
    startTime = 0,
    peak = 0,
    peakAt = 0;
const meters = [...document.querySelectorAll('#meter b')];
const compiled = WebAssembly.compile(Uint8Array.from(atob(wasm), (c) => c.charCodeAt(0)));
function monitor(splitter) {
    const results = [0, 1].map((i) => {
        const meter = context.createAnalyser();
        meter.fftSize = 2048;
        splitter.connect(meter, i);
        return { meter, data: new Float32Array(2048), value: 0 };
    });
    function update(time) {
        for (const [i, ch] of results.entries()) {
            ch.meter.getFloatTimeDomainData(ch.data);
            let v = 0;
            for (let k = 0; k < ch.data.length; ++k) v = Math.max(v, Math.abs(ch.data[k]));
            ch.value = Math.max(v, ch.value * 0.93);
            if (v > peak || time - peakAt > 800) {
                peakAt = time;
                peak = v;
            }
            const x = clamp(1 + Math.log10(ch.value) / 3);
            meters[i].style.clipPath = 'inset(0 ' + (100 - 100 * x) + '% 0 0)';
        }
        $('db').textContent = peak < 0.0001 ? '−∞ dB' : (20 * Math.log10(peak)).toFixed(1) + ' dB';
        if (capturing) $('take').textContent = duration(context.currentTime - startTime);
        requestAnimationFrame(update);
    }
    requestAnimationFrame(update);
}
function send(message) {
    if (node) node.port.postMessage(message);
    else if (initializing) queued.push(message);
}
function initialize() {
    if (context?.state === 'suspended') context.resume();
    if (initializing) return initializing;
    initializing = (async () => {
        context = new AudioContext({ latencyHint: 'interactive', sampleRate: 48000 });
        const started = context.resume();
        if (!context.audioWorklet) throw new Error('Use a secure browser context with AudioWorklet.');
        const url = URL.createObjectURL(
            new Blob(['(' + installInstrument.toString() + ')()'], { type: 'text/javascript' }),
        );
        try {
            await context.audioWorklet.addModule(url);
        } finally {
            URL.revokeObjectURL(url);
        }
        const module = await compiled;
        await started;
        node = new AudioWorkletNode(context, 'strata', {
            numberOfInputs: 0,
            numberOfOutputs: 1,
            outputChannelCount: [2],
            processorOptions: { module, values, bpm },
        });
        node.port.onmessage = ({ data }) => receive(data);
        node.onprocessorerror = () => {
            toast('Audio stopped. Save your patch and reopen the instrument.');
        };
        const splitter = context.createChannelSplitter(2);
        node.connect(splitter);
        node.connect(context.destination);
        monitor(splitter);
        for (const command of queued) send(command);
        queued = [];
    })().catch((e) => {
        console.error(e);
        initializing = null;
        queued = [];
        context?.close();
        context = null;
        node = null;
        $('engine').textContent = 'Audio unavailable';
        toast('Audio could not start. Try current Chrome or Firefox on localhost.');
    });
    return initializing;
}
function receive(m) {
    switch (m.type) {
        case 'ready':
            $('engine').textContent = '48 kHz  ·  Stereo';
            $('engine').classList.add('ready');
            break;
        case 'key':
            if (m.sequence === sequence) light(m.a, m.status === 144);
            break;
        case 'end':
            if (m.sequence === sequence) playState(false);
            break;
        case 'audio':
            take.audio.push(m);
            break;
        case 'event':
        case 'release':
        case 'edit':
            take.events.push(m);
            break;
        case 'finished':
            take.frames = m.frames;
            capturing = false;
            $('record').disabled = false;
            $('take').disabled = !m.frames;
            $('tempo').disabled = false;
            $('record').classList.remove('active');
            $('record').querySelector('span').textContent = 'Record';
            $('take').textContent = duration(m.frames / take.rate);
            if (m.frames) showTake();
            break;
    }
}
function playState(v) {
    playing = v;
    $('audition').replaceChildren(icon(v ? 'stop' : 'play', 14), v ? 'Stop' : 'Audition');
}
function stop(hard = false) {
    sequence++;
    playState(false);
    send({ type: hard ? 'panic' : 'stop' });
    held.clear();
    touches.clear();
    lit.clear();
    for (const k of $('keyboard').children) k.classList.remove('played');
    sustain = false;
    pressed($('hold'), false);
}
// Original short audition gestures. The key varies with the patch register.
function audition() {
    if (playing) {
        stop();
        return;
    }
    initialize();
    stop();
    const events = [],
        root = current.root;
    function note(step, length, pitch, velocity) {
        const key = root + pitch,
            frame = (beat) => Math.round((beat * 48000 * 60) / bpm);
        events.push({ frame: frame(step), status: 144, a: key, b: velocity });
        events.push({ frame: frame(step + length), status: 128, a: key, b: 0 });
    }
    if (values[byKey.Legato.index] > 0) {
        note(0, 1.8, 0, 92);
        note(1.7, 1.1, 7, 80);
        note(2.7, 0.96, 5, 86);
        note(3.5, 1.1, 3, 79);
    } else
        switch (current.role) {
            case 'Effects':
                if (values[byKey.Sweep.index] > 0.55)
                    note(0, Math.pow(16, values[byKey.Length.index]) + 0.15, 0, 103);
                else {
                    note(0, 1.8, 0, 109);
                    note(2, 0.85, 7, 78);
                    note(3, 1.7, 0, 104);
                }
                break;
            case 'Bass':
                note(0, 1.7, 0, 96);
                note(2, 0.55, 7, 85);
                note(2.75, 1.35, 3, 100);
                break;
            case 'Pulses':
                note(0, 4, 0, 103);
                note(0.5, 1.4, 7, 75);
                note(2, 2, 12, 82);
                break;
            case 'Keys':
                note(0, 3.9, 0, 95);
                note(0.48, 3.35, 7, 79);
                note(1, 2.7, 14, 87);
                note(2, 1.9, 15, 69);
                note(3, 1.2, 10, 74);
                break;
            case 'Brass':
                note(0, 2.7, 0, 90);
                note(0.06, 2.55, 7, 82);
                note(2.75, 1.65, 3, 99);
                break;
            default:
                note(0, 5.8, 0, 94);
                note(0.04, 5.7, 7, 76);
                note(0.9, 2, 14, 84);
                note(3, 2.85, 15, 74);
                break;
        }
    events.sort((a, b) => a.frame - b.frame);
    send({ type: 'start', sequence, events });
    playState(true);
}
$('audition').onclick = audition;
$('panic').onclick = () => stop(true);
$('tempo').onchange = () => {
    bpm = clamp(Math.round(+$('tempo').value || bpm), 30, 300);
    $('tempo').value = bpm;
    if (playing) stop();
    send({ type: 'tempo', value: bpm });
};

const keys = 'awsedftgyhujkolp;',
    touches = new Map(),
    held = new Map(),
    lit = new Map();
let octave = 0,
    sustain = false,
    port = null,
    access = null;
function light(key, on) {
    const n = Math.max(0, (lit.get(key) || 0) + (on ? 1 : -1));
    lit.set(key, n);
    $('key' + key)?.classList.toggle('played', n > 0);
}
function midi(status, a, b = 0) {
    // MIDI clocks, active sensing and SysEx are not channel events in an SMF.
    if (![128, 144, 176, 208, 224].includes(status & 240) || !(a >= 0 && a < 128 && b >= 0 && b < 128))
        return;
    if ((status & 240) === 176 && availableCC(a)) {
        if (learning) {
            learning(a);
            return;
        }
        const p = byKey[assignments.get(a)];
        if (p) {
            if (lastCC !== a || performance.now() - lastMove > 380) saveHistory();
            lastMove = performance.now();
            lastCC = a;
            change(p, b / 127);
            return;
        }
    }
    initialize();
    send({ type: 'midi', status, a, b });
    switch (status & 240) {
        case 128:
        case 144:
            light(a, (status & 240) === 144 && b > 0);
            break;
        case 176: {
            const id = { 1: 'Dynamics', 11: 'Expression', 69: 'Freeze', 74: 'Timbre', 91: 'Space' }[a];
            if (id) change(byKey[id], b / 127, false);
            if (a === 10) change(byKey.Pan, b < 64 ? b / 128 : 0.5 + (b - 64) / 126, false);
            if (a === 121) change(byKey.Expression, 1, false);
            if (a === 64 || a === 121) {
                sustain = a === 64 && b >= 64;
                pressed($('hold'), sustain);
            }
            if (a === 123 || a === 120) stop(a === 120);
            break;
        }
    }
}
function keyNum(ch) {
    return 48 + 12 * octave + keys.indexOf(ch);
}
function keyboard() {
    const box = $('keyboard');
    box.replaceChildren();
    const octaves = innerWidth < 690 ? 2 : innerWidth < 1050 ? 4 : 5;
    const whites = octaves * 7 + 1,
        low = 48 + octave * 12 - (octaves > 2 ? 12 : 0);
    let position = 0;
    for (let i = 0; i <= octaves * 12; ++i) {
        const black = [1, 3, 6, 8, 10].includes(i % 12),
            pitch = low + i;
        const key = el('button', 'key' + (black ? ' black' : ''));
        key.type = 'button';
        key.id = 'key' + pitch;
        key.dataset.pitch = pitch;
        key.tabIndex = -1;
        key.style.left = (100 * (position - (black ? 0.308 : 0))) / whites + '%';
        key.style.width = 'calc(' + (black ? 61.6 : 100) / whites + '% - 1px)';
        if (!black) position++;
        const name =
            ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'][i % 12] +
            (Math.floor(pitch / 12) - 1);
        key.setAttribute('aria-label', name);
        if (i % 12 === 0) key.append(el('small', '', name));
        const letter = keys[pitch - keyNum('a')];
        if (letter) key.append(el('span', '', letter.toUpperCase()));
        key.classList.toggle('played', lit.get(pitch) > 0);
        box.append(key);
    }
    $('oct').textContent = octave > 0 ? '+' + octave : octave;
    $('down').disabled = octave <= -3;
    $('up').disabled = octave >= 2;
}
function strike(e, key) {
    const pitch = Number(key.dataset.pitch);
    if (!Number.isInteger(pitch)) return;
    const last = touches.get(e.pointerId);
    if (last === pitch) return;
    if (last !== undefined) midi(128, last);
    const box = key.getBoundingClientRect();
    const velocity = Math.round(49 + 78 * clamp((e.clientY - box.top) / box.height));
    touches.set(e.pointerId, pitch);
    midi(144, pitch, velocity);
}
$('keyboard').onpointerdown = (e) => {
    if (e.button !== 0) return;
    e.preventDefault();
    $('keyboard').setPointerCapture(e.pointerId);
    strike(e, e.target.closest('.key') || e.target);
};
$('keyboard').onpointermove = (e) => {
    if (!touches.has(e.pointerId)) return;
    const key = document.elementFromPoint(e.clientX, e.clientY)?.closest('.key');
    if (key) strike(e, key);
};
$('keyboard').onlostpointercapture = (e) => {
    if (touches.has(e.pointerId)) midi(128, touches.get(e.pointerId));
    touches.delete(e.pointerId);
};
$('down').onclick = () => {
    octave = Math.max(-3, octave - 1);
    keyboard();
};
$('up').onclick = () => {
    octave = Math.min(2, octave + 1);
    keyboard();
};
$('hold').onclick = () => midi(176, 64, sustain ? 0 : 127);
window.addEventListener('resize', keyboard);
window.addEventListener('keydown', (e) => {
    if ($('modal').open) return;
    if (e.key === 'Escape') {
        stop(true);
        $('library').classList.remove('show');
        return;
    }
    if (e.target.matches('input:not([type=range]),select,textarea')) return;
    const k = e.key.toLowerCase();
    if (e.metaKey || e.ctrlKey) {
        if (k === 'z') {
            e.preventDefault();
            $(e.shiftKey ? 'redo' : 'undo').click();
        }
        return;
    }
    if (e.altKey || e.repeat) return;
    if (k === 'z') $('down').click();
    if (k === 'x') $('up').click();
    if (keys.includes(k) && !held.has(k)) {
        held.set(k, keyNum(k));
        midi(144, keyNum(k), e.shiftKey ? 119 : 93);
    }
    if (e.code === 'Space') {
        e.preventDefault();
        if (!sustain) {
            held.set('pedal', true);
            midi(176, 64, 127);
        }
    }
});
window.addEventListener('keyup', (e) => {
    const k = e.key.toLowerCase();
    if (held.has(k)) {
        midi(128, held.get(k));
        held.delete(k);
    }
    if (e.code === 'Space' && held.delete('pedal')) midi(176, 64, 0);
});
window.addEventListener('blur', () => {
    if (held.size || touches.size) stop();
});

function modal(title) {
    const body = $('modalBody');
    body.replaceChildren(el('h2', '', title));
    if (!$('modal').open) $('modal').showModal();
    return body;
}
function action(parent, label, fn, cls = '') {
    const b = el('button', cls, label);
    b.onclick = fn;
    parent.append(b);
    return b;
}
function learn(p) {
    const body = modal('MIDI · ' + p.name);
    const found = assignedCC(p.key);
    const menu = el('select');
    menu.setAttribute('aria-label', 'MIDI controller number');
    menu.add(new Option('Unassigned', ''));
    for (let i = 1; i < 120; ++i)
        if (availableCC(i)) {
            const target = byKey[assignments.get(i)];
            menu.add(new Option('CC' + i + (target ? ' · ' + target.name : ''), i));
        }
    menu.value = found || '';
    body.append(
        el(
            'p',
            '',
            port
                ? 'Move a free controller or choose a number.'
                : 'Choose a number here. Connect a keyboard via MIDI to learn from its knobs.',
        ),
        menu,
    );
    const message = el('p');
    body.append(message);
    menu.onchange = () => {
        const other = byKey[assignments.get(+menu.value)];
        message.textContent =
            other && other !== p
                ? 'This replaces the mapping to ' + other.name + '.'
                : 'Mappings apply to every sound in this browser. Standard performance controllers stay reserved.';
    };
    menu.onchange();
    learning = (number) => {
        menu.value = number;
        menu.onchange();
    };
    const row = el('div', 'actions');
    body.append(row);
    action(
        row,
        'Apply',
        () => {
            const cc = +menu.value;
            if (found) assignments.delete(found);
            if (cc) assignments.set(cc, p.key);
            store('mapping', Object.fromEntries(assignments));
            $('modal').close();
            toast(p.name + (cc ? ' · CC' + cc + ' assigned' : ' · Controller removed'));
        },
        'primary',
    );
    action(row, 'Cancel', () => $('modal').close());
}
$('modal').addEventListener('close', () => (learning = null));
$('midi').onclick = async () => {
    if (!navigator.requestMIDIAccess) {
        toast('Web MIDI requires a supported browser such as Chrome and a secure context.');
        return;
    }
    try {
        initialize();
        access ||= await navigator.requestMIDIAccess();
        const body = modal('MIDI input');
        const select = el('select');
        select.setAttribute('aria-label', 'MIDI input');
        select.add(new Option('Computer keyboard only', ''));
        for (const input of access.inputs.values()) select.add(new Option(input.name, input.id));
        select.value = port?.id || '';
        body.append(
            select,
            el(
                'p',
                '',
                access.inputs.size
                    ? 'All channels · CC1 dynamics · CC11 expression · CC64 sustain · CC69 freeze · CC74 timbre · CC91 space.'
                    : 'No MIDI inputs detected. Connect a controller and reopen this menu.',
            ),
        );
        const row = el('div', 'actions');
        body.append(row);
        action(
            row,
            'Apply',
            () => {
                if (port) port.onmidimessage = null;
                stop();
                port = access.inputs.get(select.value);
                if (port) port.onmidimessage = ({ data }) => midi(...data);
                pressed($('midi'), !!port);
                $('midi').title = port?.name || 'Connect a MIDI input';
                $('modal').close();
            },
            'primary',
        );
        access.onstatechange = () => {
            if (port?.state === 'disconnected') {
                port = null;
                stop();
                pressed($('midi'), false);
                toast('MIDI input disconnected.');
            }
        };
    } catch {
        toast('MIDI permission unavailable. The on-screen keyboard is still active.');
    }
};

function duration(seconds) {
    return pad(Math.floor(seconds / 60)) + ':' + pad(Math.floor(seconds % 60));
}
function download(blob, name, ext) {
    const a = el('a');
    a.download = (name.replace(/[^a-z0-9_-]+/gi, ' ').trim() || 'Strata') + '.' + ext;
    a.href = URL.createObjectURL(blob);
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 30000);
}
let takeUrl;
$('modal').addEventListener('close', () => {
    $('modalBody').querySelector('audio')?.pause();
    if (takeUrl) URL.revokeObjectURL(takeUrl);
    takeUrl = null;
});
function showTake() {
    const body = modal('Performance · ' + duration(take.frames / take.rate));
    body.append(el('p', '', take.name + ' · ' + take.bpm + ' BPM'));
    const player = el('audio');
    player.controls = true;
    player.setAttribute('aria-label', 'Listen to take');
    if (!take.wav) {
        take.wav = wavFile(take);
        take.audio = [];
    }
    takeUrl = URL.createObjectURL(take.wav);
    player.src = takeUrl;
    body.append(player);
    body.append(
        el(
            'p',
            '',
            'WAV captures the full sound. MIDI includes notes, controllers and 14-bit Strata edits. Save the initial patch with the MIDI for rendering.',
        ),
    );
    const row = el('div', 'actions');
    body.append(row);
    action(row, '24-bit WAV', () => download(take.wav, take.name, 'wav'), 'primary');
    action(row, 'MIDI', () => download(midiFile(take), take.name, 'mid'));
    action(row, 'Initial patch', () => exportPatch(take.name, take.values));
    action(row, 'New take', () => {
        $('modal').close();
        beginCapture();
    });
}
$('take').onclick = showTake;
async function beginCapture() {
    $('record').disabled = true;
    await initialize();
    $('record').disabled = false;
    if (!node) return;
    take = {
        audio: [],
        events: [],
        rate: context.sampleRate,
        bpm,
        name: current.name,
        values: values.slice(),
    };
    startTime = context.currentTime;
    capturing = true;
    $('record').classList.add('active');
    $('record').querySelector('span').textContent = 'Stop';
    $('tempo').disabled = true;
    $('take').disabled = true;
    send({ type: 'record' });
}
$('record').onclick = () => {
    if (capturing) {
        $('record').disabled = true;
        send({ type: 'finish' });
    } else if (take?.frames) showTake();
    else beginCapture();
};

function validName(name) {
    return name.trim() && !/[\x00-\x1f\x7f]/.test(name) && new TextEncoder().encode(name).length <= 128;
}
function exportPatch(name, settings) {
    if (!validName(name)) return toast('Enter a short patch name.');
    const data = [
        'STRATA 2',
        'Name=' + name,
        ...params.map((p) => p.key + '=' + Math.fround(settings[p.index]).toPrecision(9)),
    ];
    download(new Blob([data.join('\n') + '\n'], { type: 'text/plain' }), name, 'strata');
}
function decodePatch(text) {
    const rows = text.replace(/\r\n/g, '\n').split('\n');
    if (rows.at(-1) === '') rows.pop();
    const header = rows.shift();
    const count = header === 'STRATA 1' ? legacyCount : params.length;
    if (!['STRATA 1', 'STRATA 2'].includes(header) || !rows[0]?.startsWith('Name=')) throw Error('Header');
    const name = rows.shift().slice(5);
    if (!validName(name) || rows.length !== count) throw Error('Snapshot');
    const data = new Map();
    for (const row of rows) {
        const i = row.indexOf('=');
        const token = row.slice(i + 1);
        if (i < 1 || !/^[-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?$/i.test(token)) throw Error('Value');
        data.set(row.slice(0, i), Math.fround(Number(token)));
    }
    const values = params.map((p) => {
        if (p.index >= count) return p.init;
        const x = data.get(p.key);
        if (!(x >= 0 && x <= 1)) throw Error(p.name);
        const steps = p.menu.length - 1;
        return steps > 0 ? Math.round(x * steps) / steps : x;
    });
    return {
        name,
        values,
        role: 'User',
        root: 55,
        description: 'Imported patch · Save to keep in your library.',
    };
}
$('file').onchange = async (e) => {
    const file = e.target.files[0];
    e.target.value = '';
    if (!file) return;
    try {
        if (file.size > 16384) throw Error('Size');
        const p = decodePatch(await file.text());
        choose(p);
        $('library').classList.remove('show');
        toast('Patch loaded. Use Save to keep it.');
    } catch {
        toast('Invalid or incomplete Strata patch.');
    }
};
$('import').onclick = () => $('file').click();
$('save').onclick = () => {
    const body = modal('Save sound');
    const title = el('input');
    title.value = current.name;
    title.maxLength = 48;
    title.setAttribute('aria-label', 'Patch name');
    body.append(
        title,
        el('p', '', 'Save to this browser or download a patch for the Strata plug-in and MIDI renderer.'),
    );
    const row = el('div', 'actions');
    body.append(row);
    const save = action(
        row,
        'Save to library',
        () => {
            const name = title.value.trim();
            if (!validName(name)) return title.focus();
            const isNew = userBank.every((p) => p.name !== name);
            if (!isNew && save.textContent !== 'Replace existing') {
                save.textContent = 'Replace existing';
                return;
            }
            const p = {
                name,
                values: values.slice(),
                role: 'User',
                root: current.root,
                description: 'Personal patch · ' + current.root + ' MIDI root',
            };
            userBank = [p, ...userBank.filter((old) => old.name !== name)];
            const ok = store('patches', userBank);
            $('role').value = 'User';
            $('search').value = '';
            starredOnly = false;
            choose(p);
            $('modal').close();
            if (ok) toast('Saved to your library.');
        },
        'primary',
    );
    title.oninput = () => (save.textContent = 'Save to library');
    action(row, 'Download .strata', () => {
        if (validName(title.value.trim())) exportPatch(title.value.trim(), values);
        else title.focus();
    });
    if (userBank.includes(current))
        action(row, 'Delete', (e) => {
            if (e.target.textContent !== 'Confirm delete') {
                e.target.textContent = 'Confirm delete';
                return;
            }
            userBank = userBank.filter((p) => p !== current);
            store('patches', userBank);
            $('role').value = 'All sounds';
            choose(library.presets[0]);
            $('modal').close();
        });
    title.focus();
    title.select();
};
$('help').onclick = () => {
    const body = modal('Playing Strata');
    body.innerHTML +=
        '<p><b>Listen</b> · Select a sound in the library to hear a short phrase. Audition repeats it. Escape clears every voice and tail.</p>' +
        '<p><b>Play</b> · Use A W S E D F T G Y H U J K for a chromatic octave. Shift plays harder. Z and X shift octaves. Space holds the pedal. On screen, press lower on a key for more velocity.</p>' +
        '<p><b>Shape</b> · Drag a dial vertically. Hold Shift for fine edits. Double-click a control to return to its saved value. Click a layer name to mute or enable it, then play a new note. Switch between A and B to compare two edits of a sound.</p>' +
        '<p><b>MIDI learn</b> · Right-click a sound control, move a free MIDI knob or select a CC number, then click Apply. Choose Unassigned to clear it.</p>' +
        '<p><b>Grains</b> · Play Lantern Wake. Switch Freeze to Hold to keep the chord in motion. Move Grain mix to hear more or less of it. Choose Live to release it.</p>' +
        '<p><b>Animate</b> · Choose a source and destination under Modulation. Move depth away from centre. For a pattern choose Steps and draw the 16 values below. The rate sets the length of a step.</p>' +
        '<p><b>Capture</b> · Record up to ten minutes. Allow the reverb to fade before you stop. Download a take before starting another. Saved sounds stay in this browser. Use the upload icon in Library to open a patch file.</p>';
    action(body, 'Software notices', () =>
        download(new Blob([$('notices').textContent], { type: 'text/plain' }), 'Strata notices', 'txt'),
    );
};
$('modal').addEventListener('click', (e) => {
    if (e.target === $('modal') && !$('modal').matches(':hover')) $('modal').close();
});
for (const [key, name] of Object.entries(panelNames)) {
    const tab = el('button', '', name);
    tab.dataset.group = key;
    tab.onclick = () => page(key);
    $('tabs').append(tab);
}
for (const p of params.filter((p) => p.group === 'Mix')) $('levels').append(control(p));
$('level').append(control(byKey.Master));
page('Play');
keyboard();
choose(current);
new ResizeObserver(drawTerrain).observe($('terrain'));
