// The page side of webfront::graphics::RegionChannel (ADR-031 section 10.4): tells the host which parts of a page drawn over
// a native scene are its own, so that the host gives every other contact to the scene without asking the page.

const VERSION = 1;
const MAX_REGIONS = 256;
const RETRIES = 5;
const MODAL = 'dialog:modal, [data-webfront-modal], [role="menu"], [popover]:popover-open';

function visible(view, element) {
    for (let node = element; node; node = node.parentElement) {
        const style = view.getComputedStyle(node);
        if (style.display === 'none') return false;
    }
    const style = view.getComputedStyle(element);
    return style.visibility !== 'hidden' && style.pointerEvents !== 'none';
}

// Whether an element is drawn at all, whether or not it takes the pointer.
function shown(view, element) {
    return element.getClientRects().length > 0 && view.getComputedStyle(element).visibility !== 'hidden';
}

// Whether this ancestor is the containing block of its absolutely (or fixed) positioned descendants.
function contains(style, position) {
    if (position === 'absolute' && style.position !== 'static') return true;
    return [style.transform, style.translate, style.scale, style.rotate, style.perspective, style.filter, style.backdropFilter]
        .some(value => value && value !== 'none') || /layout|paint|strict|content/.test(style.contain)
        || /transform|perspective|filter|translate|scale|rotate/.test(style.willChange);
}

// The part of an element that its scrolling and clipping ancestors let through.
function clipped(view, element) {
    const box = element.getBoundingClientRect();
    let left = box.left, top = box.top, right = box.right, bottom = box.bottom;
    let position = view.getComputedStyle(element).position;
    for (let node = element.parentElement; node && node !== view.document.documentElement; node = node.parentElement) {
        const style = view.getComputedStyle(node);
        // An absolutely or fixed positioned element is not clipped by what lies between it and its containing block.
        if ((position === 'absolute' || position === 'fixed') && !contains(style, position)) continue;
        const horizontal = style.overflowX !== 'visible', vertical = style.overflowY !== 'visible';
        if (horizontal || vertical) {
            const limit = node.getBoundingClientRect();
            // Each axis on its own: `overflow-x: clip` leaves the other one visible.
            if (horizontal) [left, right] = [Math.max(left, limit.left), Math.min(right, limit.right)];
            if (vertical) [top, bottom] = [Math.max(top, limit.top), Math.min(bottom, limit.bottom)];
        }
        position = style.position;
    }
    return {left, top, right, bottom};
}

// Whether a scene hole is painted over a page element: the engine's own hit test, which knows every stacking context, on a
// grid over their overlap, its edges included, at most 8 CSS pixels apart up to 33 samples a side. Where one sample finds the
// page on top, or none can say, the page keeps the overlap.
function holeOnTop(view, selector, hole, page) {
    const left = Math.max(hole.box.left, page.box.left) + 0.5, right = Math.min(hole.box.right, page.box.right) - 0.5;
    const top = Math.max(hole.box.top, page.box.top) + 0.5, bottom = Math.min(hole.box.bottom, page.box.bottom) - 0.5;
    const columns = Math.min(32, Math.max(1, Math.ceil((right - left) / 8)));
    const rows = Math.min(32, Math.max(1, Math.ceil((bottom - top) / 8)));
    let found = false;
    for (let row = 0; row <= rows; ++row) {
        for (let column = 0; column <= columns; ++column) {
            const hits = view.document.elementsFromPoint(left + (right - left) * column / columns, top + (bottom - top) * row / rows);
            for (const element of hits) {
                const owner = element.closest(selector);
                if (owner === page.element) return false;
                if (owner === hole.element) {
                    found = true;
                    break;
                }
            }
        }
    }
    return found;
}

// The order of overlapping regions only matters between the page's and the scene's holes: each such pair is put in the order
// the engine paints it, the others keep the order of the document. Contradicting pairs leave the holes at the bottom.
function stacked(view, selector, found) {
    const above = found.map(() => []), waiting = found.map(() => 0);
    found.forEach((hole, i) => {
        if (hole.region.kind !== 'scene') return;
        found.forEach((other, j) => {
            const a = hole.box, b = other.box;
            if (other.region.kind !== 'page' || a.left >= b.right || b.left >= a.right || a.top >= b.bottom || b.top >= a.bottom) return;
            const [low, high] = holeOnTop(view, selector, hole, other) ? [j, i] : [i, j];
            above[low].push(high);
            ++waiting[high];
        });
    });
    const sorted = [], ready = found.map((_, i) => i).filter(i => !waiting[i]);
    while (ready.length) {
        ready.sort((a, b) => a - b);
        const next = ready.shift();
        sorted.push(found[next]);
        for (const high of above[next])
            if (!--waiting[high]) ready.push(high);
    }
    if (sorted.length === found.length) return sorted;
    return [...found].sort((a, b) => (a.region.kind === 'page') - (b.region.kind === 'page'));
}

/** The regions of the page as the host expects them: in CSS pixels of the visual viewport, from the bottom to the top. */
export function collectRegions(view = globalThis, {selector = '[data-webfront-region]', modal = MODAL,
    viewport = view.visualViewport} = {}) {
    const offsetX = viewport?.offsetLeft ?? 0, offsetY = viewport?.offsetTop ?? 0;
    const width = viewport?.width ?? view.innerWidth, height = viewport?.height ?? view.innerHeight;
    const covered = [...view.document.querySelectorAll(modal)].some(element => shown(view, element));
    const found = [];
    for (const element of view.document.querySelectorAll(selector)) {
        if (!visible(view, element)) continue;
        const box = clipped(view, element);
        const left = Math.max(box.left - offsetX, 0), top = Math.max(box.top - offsetY, 0);
        const right = Math.min(box.right - offsetX, width), bottom = Math.min(box.bottom - offsetY, height);
        if (right <= left || bottom <= top) continue;
        found.push({element, box: {left: left + offsetX, top: top + offsetY, right: right + offsetX, bottom: bottom + offsetY},
            region: {x: left, y: top, width: right - left, height: bottom - top,
                kind: element.getAttribute('data-webfront-region') === 'scene' ? 'scene' : 'page'}});
    }
    return {viewportWidth: width, viewportHeight: height, modal: covered,
        regions: stacked(view, selector, found).map(entry => entry.region)};
}

// A publication beyond the bounds is refused by the host: a page with too many regions takes the whole view instead.
function encode(description) {
    if (description.regions.length > MAX_REGIONS) return {modal: true, values: new Float64Array(0)};
    const values = new Float64Array(description.regions.length * 5);
    description.regions.forEach((region, index) => values.set(
        [region.x, region.y, region.width, region.height, region.kind === 'scene' ? 1 : 0], index * 5));
    return {modal: description.modal, values};
}

/**
 * Publishes the regions of the page to its host, after each change that can move them, at most once per frame.
 * Elements marked `data-webfront-region` are the page's (`data-webfront-region="scene"` makes a hole); an open menu or modal
 * takes the whole view.
 */
export function publishRegions(webFront, options = {}) {
    const view = options.target ?? globalThis;
    const report = options.onError ?? (error => console.error('WebFront regions', error));
    const documentId = Math.floor(Math.random() * 0x7fffffff) + 1;
    let generation = 0, epoch = 0, sequence = 0, failures = 0, sent = '', scheduled = false, disposed = false;

    let fallback = 0;
    const send = () => {
        if (!scheduled) return;
        scheduled = false;
        view.clearTimeout(fallback);
        if (disposed || epoch === 0) return;
        const description = collectRegions(view, options);
        const {modal, values} = encode(description);
        const key = `${generation}|${epoch}|${description.viewportWidth}|${description.viewportHeight}|${modal}|${values}`;
        if (key === sent) return;
        sent = key;
        webFront.cppFunction('graphics.regions.publish')(VERSION, documentId, ++sequence, generation, epoch,
            description.viewportWidth, description.viewportHeight, modal, values).then(() => { failures = 0; }, error => {
            report(error);
            if (disposed || failures >= RETRIES) return;
            sent = '';
            view.setTimeout(schedule, 100 * 2 ** failures++);
        });
    };
    const schedule = () => {
        if (scheduled || disposed) return;
        scheduled = true;
        view.requestAnimationFrame(send);
        fallback = view.setTimeout(send, 100);  // a page that draws no frame still publishes
    };

    const sizes = new view.ResizeObserver(schedule);
    const watch = () => {
        sizes.disconnect();
        sizes.observe(view.document.documentElement);
        // An ancestor that resizes changes what it clips, without the marked element changing size.
        for (const element of view.document.querySelectorAll(options.selector ?? '[data-webfront-region]'))
            for (let node = element; node && node !== view.document.documentElement; node = node.parentElement)
                sizes.observe(node);
    };
    const changes = new view.MutationObserver(records => {
        if (records.some(record => record.type === 'childList' || record.attributeName === 'data-webfront-region')) watch();
        schedule();
    });
    changes.observe(view.document.documentElement, {subtree: true, childList: true, attributes: true, characterData: true});
    watch();
    const events = [[view, 'scroll'], [view, 'resize'], [view, 'orientationchange'], [view.document, 'transitionend'],
        [view.document, 'animationend'], [view.document, 'toggle'], [view.visualViewport, 'resize'],
        [view.visualViewport, 'scroll']].filter(([target]) => target);
    for (const [target, name] of events) target.addEventListener(name, schedule, {capture: true, passive: true});

    const registry = {
        // Called by the host: the surface or its geometry changed, or it asks for the regions again.
        epoch(nextGeneration, nextEpoch) {
            generation = nextGeneration;
            epoch = nextEpoch;
            failures = 0;
            sent = '';
            schedule();
        },
    };
    view.webfrontRegions = registry;
    // The host may not have its session yet: the page asks again, less often each time, until it is heard.
    let again = 0, wake = null;  // `wake` ends the wait before the next attempt, when there is one
    const attach = async (delay = 100) => disposed ? undefined : webFront.cppFunction('graphics.regions.attach')().catch(error => {
        report(error);
        if (disposed) return;
        view.clearTimeout(again);
        return new Promise(resolve => {
            wake = () => {
                wake = null;
                view.clearTimeout(again);
                resolve();
            };
            again = view.setTimeout(() => wake?.(), delay);
        }).then(() => attach(Math.min(2 * delay, 2000)));
    });
    const ready = webFront.ready.then(() => attach());
    ready.catch(report);
    // A reconnection is a new caller on the host's side: it attaches again, and is told what to measure for.
    const offReconnect = webFront.onReconnect?.(() => wake ? wake() : void attach());

    return {
        ready,
        /** For a change that no event announces, such as a script moving an element by a transform. */
        refresh: schedule,
        dispose() {
            // Nothing will be measured any more: the page takes the whole view back before the last regions grow false.
            if (!disposed && epoch !== 0)
                webFront.cppFunction('graphics.regions.publish')(VERSION, documentId, ++sequence, generation, epoch,
                    view.innerWidth, view.innerHeight, true, new Float64Array(0)).catch(report);
            disposed = true;
            wake?.();  // `ready` settles: nothing more is asked
            offReconnect?.();
            sizes.disconnect();
            changes.disconnect();
            for (const [target, name] of events) target.removeEventListener(name, schedule, {capture: true});
            if (view.webfrontRegions === registry) delete view.webfrontRegions;
        },
    };
}
