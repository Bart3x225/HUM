// Looks that some songs bring along. Shared by the card (QML) and the stream page,
// so nothing here may depend on either. All drawings are HUM's own.

// Each can be changed in the settings; cfg.looks holds only what differs from this.
const sceneLooks = {
    "soul":          { base: "#000000", ink: "#ffffff", accent: "#ff2020", curve: 0, face: "pixel", typed: true, opacity: 100 },
    "soul-blue":     { base: "#000000", ink: "#ffffff", accent: "#3c6cff", curve: 0, face: "pixel", typed: true, opacity: 100 },
    "fire":          { base: "#1c0603", ink: "#ffe9d6", accent: "#ff5a24", curve: 4, kick: 160 },
    "terminal":      { base: "#170d00", ink: "#ffb53a", accent: "#ff9a1f", curve: 6, face: "mono", typed: true },
    "terminal-blue": { base: "#03121c", ink: "#9fdcff", accent: "#38a9f5", curve: 6, face: "mono", typed: true },
    "blocks":        { base: "#0b1030", ink: "#ffffff", accent: "#37d6e0", curve: 4 }
}

function sceneFor(media) {
    const title = media.title || "", artist = media.artist || ""
    const names = title + "\n" + (media.album || "") // A browser puts everything in the title.
    const all = names + "\n" + artist
    if (/\btoby fox\b/i.test(all) || /\b(undertale|deltarune)\b/i.test(names))
        return /megalovania/i.test(title) ? "soul-blue" : "soul"
    if (/\bmick gordon\b/i.test(all) || /\bdoom\b.*\b(eternal|dark ages|2016|ost|soundtrack)\b/i.test(names))
        return "fire"
    // Other songs share these titles, so something else has to fit as well.
    if (/\b(ellen mclain|jonathan coulton|glados|aperture science|portal)\b/i.test(all)) {
        if (/\bstill alive\b/i.test(title)) return "terminal"
        if (/\bwant you gone\b/i.test(title)) return "terminal-blue"
    }
    if (/korobe[iy]?niki|korobushka|коробейники|коробушка/i.test(title)
            || /\btetris\b.*\b(theme|type|effect|ost|soundtrack|music)\b|\btheme\b.*\btetris\b/i.test(names))
        return "blocks"
    return ""
}

// The drawings take the place of the twelve bars, in an area of 72 by 36.
function sceneDraws(scene) { return scene === "fire" || scene === "blocks" }

// One step is a thirtieth of a second. `bars` are heights from 0 to 1.
function sceneStep(scene, state, bars) {
    if (scene === "fire") {
        const wide = 24, high = 12
        if (!state.heat) state.heat = new Array(wide * high).fill(0)
        const heat = state.heat
        for (let x = 0; x < wide; ++x)
            heat[(high - 1) * wide + x] = Math.min(1, 0.25 + 0.95 * (bars[x >> 1] || 0))
        // Heat climbs a row per step, drifts sideways and cools on the way.
        for (let y = 0; y < high - 1; ++y) {
            for (let x = 0; x < wide; ++x) {
                const from = Math.min(wide - 1, Math.max(0, x + Math.floor(Math.random() * 3) - 1))
                heat[y * wide + x] = Math.max(0, heat[(y + 1) * wide + from] - 0.14 * Math.random())
            }
        }
    } else if (scene === "blocks") {
        if (!state.columns) state.columns = Array.from({ length: 12 }, () => ({ rows: 0, want: 0, fall: -1, wait: 0 }))
        state.columns.forEach((column, i) => {
            const now = 6 * (bars[i] || 0)
            column.want = now > column.want ? now : column.want + 0.12 * (now - column.want)
            const rows = Math.round(column.want)
            if (column.fall >= 0) {
                column.fall += 1.5
                if (column.fall >= 5 - column.rows) { // Landed on the stack.
                    column.fall = -1
                    column.rows = Math.min(6, column.rows + 1)
                }
            } else if (rows > column.rows) {
                column.fall = 0
            } else if (rows < column.rows && ++column.wait > 2) {
                column.wait = 0
                --column.rows
            }
        })
    }
}

// From a color ("#rrggbb") towards black (share below 0) or white.
function sceneShade(tone, share) {
    return "#" + [1, 3, 5].map(at => {
        const part = parseInt(tone.slice(at, at + 2), 16)
        return Math.round(share < 0 ? part * (1 + share) : part + (255 - part) * share).toString(16).padStart(2, "0")
    }).join("")
}

// With a `tone`, an accent color of the user's own, the drawing takes its shades.
function scenePaint(scene, state, ctx, tone) {
    if (scene === "fire" && state.heat) {
        const shades = tone ? [-0.75, -0.5, -0.2, 0, 0.3, 0.6, 0.85].map(share => sceneShade(tone, share)) : ["#4a0d06", "#8c1a08", "#cf3510", "#f4641b", "#ffa02e", "#ffd75e", "#fff6c8"]
        state.heat.forEach((heat, i) => {
            if (heat < 0.12) return
            ctx.fillStyle = shades[Math.min(6, Math.floor((heat - 0.12) * 8))]
            ctx.fillRect(i % 24 * 3, Math.floor(i / 24) * 3, 3, 3)
        })
    } else if (scene === "blocks" && state.columns) {
        const shades = tone ? [0, 0.35, -0.3, 0.55, -0.15, 0.2, -0.45].map(share => sceneShade(tone, share)) : ["#37d6e0", "#f2c930", "#a45ce0", "#55cc55", "#ec4b4b", "#4f78ee", "#f08c32"]
        const block = (x, row, shade) => {
            ctx.fillStyle = shades[shade % 7]
            ctx.fillRect(x * 6, row * 6, 5, 5)
            ctx.fillStyle = "rgba(255,255,255,0.4)"
            ctx.fillRect(x * 6, row * 6, 5, 1)
        }
        state.columns.forEach((column, x) => {
            for (let n = 0; n < column.rows; ++n)
                block(x, 5 - n, (x >> 1) + n * 3)
            if (column.fall >= 0)
                block(x, column.fall, (x >> 1) + column.rows * 3)
        })
    }
}

// A heart of 7 by 6 pixels.
function sceneHeart(ctx, color, pixel) {
    ctx.fillStyle = color;
    ["0110110", "1111111", "1111111", "0111110", "0011100", "0001000"].forEach((row, y) => {
        for (let x = 0; x < 7; ++x)
            if (row[x] === "1") ctx.fillRect(x * pixel, y * pixel, pixel, pixel)
    })
}
