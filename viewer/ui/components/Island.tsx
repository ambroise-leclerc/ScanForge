import {AnimatePresence, motion} from 'motion/react';
import {type MouseEvent, useEffect, useRef, useState} from 'react';
import {T, viewer} from '../bridge';
import {Glass, soft, spring} from '../glass';
import {big, bytes, decimal, length, number, t} from '../i18n';
import {currentFrame, onFrame, set, useStore} from '../store';

/// A number drawn at the pace of the frames, without React.
function Live({read, every = 4}: {read: (frame: ArrayLike<number>) => string; every?: number}) {
    const element = useRef<HTMLSpanElement>(null);
    useEffect(() => {
        let turn = 0;
        const show = (frame: ArrayLike<number>) => {
            if (turn++ % every === 0 && element.current) element.current.textContent = read(frame);
        };
        show(currentFrame());
        return onFrame(show);
    }, [read, every]);
    return <span ref={element} className="live" />;
}

/// The time of the last frames, as a curve that flows.
function Curve() {
    const canvas = useRef<HTMLCanvasElement>(null);
    useEffect(() => {
        const context = canvas.current!.getContext('2d')!;
        const ratio = devicePixelRatio || 1, width = 404, height = 64;
        canvas.current!.width = width * ratio;
        canvas.current!.height = height * ratio;
        context.scale(ratio, ratio);
        const values: number[] = Array(101).fill(0);
        const accent = getComputedStyle(document.documentElement).getPropertyValue('--accent');
        return onFrame((frame) => {
            values.push(frame[T.presented] ? frame[T.gpu] : 0);
            values.shift();
            context.clearRect(0, 0, width, height);
            const y = (v: number) => height - 3 - Math.min(v, 16.7) / 16.7 * (height - 8);
            context.strokeStyle = 'rgba(255,255,255,.14)';
            context.setLineDash([2, 5]);
            context.beginPath();
            context.moveTo(0, y(16.6));
            context.lineTo(width, y(16.6));
            context.stroke();
            context.setLineDash([]);
            context.beginPath();
            values.forEach((v, i) => {
                const x = i / 100 * width;
                if (i === 0) context.moveTo(x, y(v));
                else context.bezierCurveTo(x - 2, y(values[i - 1]), x - 2, y(v), x, y(v));
            });
            context.strokeStyle = accent;
            context.lineWidth = 2;
            context.stroke();
            context.lineTo(width, height);
            context.lineTo(0, height);
            const fill = context.createLinearGradient(0, 0, 0, height);
            fill.addColorStop(0, `color-mix(in srgb, ${accent} 45%, transparent)`);
            fill.addColorStop(1, 'transparent');
            context.fillStyle = fill;
            context.fill();
        });
    }, []);
    return <canvas ref={canvas} className="curve" />;
}

function Ring() {
    const arc = useRef<SVGCircleElement>(null);
    const group = useRef<SVGSVGElement>(null);
    useEffect(() => onFrame((frame) => {
        const asked = frame[T.loading] + frame[T.waiting];
        const part = frame[T.state] === 1 ? Math.max(0.06, frame[T.progress]) : asked > 0 ? Math.max(0.08, frame[T.nodes] / (frame[T.nodes] + asked)) : 1;
        arc.current?.style.setProperty('stroke-dashoffset', String(44 * (1 - part)));
        group.current?.classList.toggle('busy', asked > 0 || frame[T.state] === 1);
    }), []);
    return <svg ref={group} className="ring" width="18" height="18" viewBox="0 0 18 18"><circle cx="9" cy="9" r="7" /><circle ref={arc} className="arc" cx="9" cy="9" r="7" strokeDasharray="44" /></svg>;
}

const stat = (label: string, read: (frame: ArrayLike<number>) => string) => ({label, read});
const stats = [
    stat(t.drawn, (f) => { const [v, unit] = big(f[T.drawn]); return `${v} ${unit}`; }),
    stat(t.resident, (f) => { const [v, unit] = big(f[T.resident]); return `${v} ${unit}`; }),
    stat(t.gpu, (f) => f[T.presented] ? `${decimal(f[T.gpu], 1)} ms` : t.idle),
    stat(t.memory, (f) => bytes(f[T.memory])),
    stat(t.network, (f) => f[T.rate] > 1000 ? `${bytes(f[T.rate])}/s` : bytes(f[T.received])),
    stat(t.detailStat, (f) => f[T.detail] ? length(f[T.detail]) : '–'),
];
const readRate = (f: ArrayLike<number>) => f[T.presented] ? `${number(f[T.fps])} fps` : t.idle;

export function Island() {
    const {cloud, opening, island, device, gallery} = useStore((s) => s);
    const [frozen, setFrozen] = useState(false);
    const freeze = () => {
        setFrozen(true);
        // Two frames, so that the message is on the screen; then nothing of the page runs, and the scene goes on.
        requestAnimationFrame(() => requestAnimationFrame(() => {
            void viewer.walk(0, 0, 0);
            setTimeout(() => {
                for (const end = performance.now() + 2000; performance.now() < end;);
                setFrozen(false);
            }, 60);
        }));
    };
    const title = opening ? opening.title : cloud?.title || 'ScanForge';
    const shown = !gallery || opening;
    return <AnimatePresence>
        {shown && <Glass key="island" layout radius={island ? 30 : 23} className="island" initial={{y: -80, opacity: 0}} animate={{y: 0, opacity: 1}} exit={{y: -80, opacity: 0}} transition={soft}
            role="status" onClick={() => !island && set({island: true})} style={{width: island ? 452 : 'auto', cursor: island ? 'default' : 'pointer'}}>
            <motion.div layout="position" className="island-head" onClick={(e: MouseEvent) => { if (island) { e.stopPropagation(); set({island: false}); } }}>
                <Ring />
                <AnimatePresence mode="popLayout" initial={false}>
                    <motion.span key={title} className="island-title" initial={{y: 14, opacity: 0, filter: 'blur(6px)'}} animate={{y: 0, opacity: 1, filter: 'blur(0px)'}} exit={{y: -14, opacity: 0, filter: 'blur(6px)'}} transition={spring}>{title}</motion.span>
                </AnimatePresence>
                {opening ? <span className="dim">{t.stages[opening.stage] ?? opening.stage}{opening.fraction > 0 && opening.fraction < 1 ? ` ${Math.round(opening.fraction * 100)} %` : '…'}</span> : <span className="dim rate"><Live read={readRate} every={12} /></span>}
            </motion.div>
            <AnimatePresence>
                {island && cloud && <motion.div key="more" className="island-more" initial={{opacity: 0, height: 0}} animate={{opacity: 1, height: 'auto'}} exit={{opacity: 0, height: 0}} transition={soft}>
                    <Curve />
                    <div className="stats">{stats.map((s, i) => <motion.div key={s.label} initial={{opacity: 0, y: 10}} animate={{opacity: 1, y: 0}} transition={{...spring, delay: 0.04 * i}}><span>{s.label}</span><b><Live read={s.read} /></b></motion.div>)}</div>
                    <dl className="facts">
                        <div><dt>{cloud.format || 'ScanForge'}{cloud.parts > 1 ? ` × ${cloud.parts}` : ''}</dt><dd>{cloud.points ? `${number(cloud.points)} ${t.points}` : ''}</dd></div>
                        {cloud.width > 0 && cloud.uri && <div><dt>{t.surface}</dt><dd>{length(cloud.width)} × {length(cloud.depth)}{cloud.crs ? ` · ${cloud.crs}` : ''}</dd></div>}
                        <div><dt>{t.device}</dt><dd>{device}</dd></div>
                        {cloud.credit && <div><dt>©</dt><dd>{cloud.credit}</dd></div>}
                    </dl>
                    <button className={`freeze ${frozen ? 'on' : ''}`} id="freeze" onClick={freeze} disabled={frozen}><b>{frozen ? t.frozen : t.freeze}</b><small>{t.freezeHint}</small></button>
                </motion.div>}
            </AnimatePresence>
        </Glass>}
    </AnimatePresence>;
}
