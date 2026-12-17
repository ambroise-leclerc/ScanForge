import {AnimatePresence, animate, motion, type MotionValue, useMotionTemplate, useMotionValue, useSpring, useTransform} from 'motion/react';
import {type PointerEvent, useEffect, useRef, useState} from 'react';
import {type FileEntry, type Place, viewer} from '../bridge';
import {Glass, soft, spring} from '../glass';
import {big, bytes, t} from '../i18n';
import * as Icon from '../icons';
import {open, set, useStore} from '../store';

const step = 268;

function Card({place, index, position, onChoose}: {place: Place; index: number; position: MotionValue<number>; onChoose: (index: number, front: boolean) => void}) {
    const away = useTransform(position, (p) => index - p);
    const x = useTransform(away, (d) => d * step - Math.sign(d) * Math.min(Math.abs(d), 1) * -46);
    const z = useTransform(away, (d) => -Math.min(Math.abs(d), 1) * 190 - Math.max(0, Math.abs(d) - 1) * 46);
    const opacity = useTransform(away, (d) => Math.max(0, 1 - Math.max(0, Math.abs(d) - 2.2) * 0.65));
    const zIndex = useTransform(away, (d) => 50 - Math.round(Math.abs(d) * 4));
    const shade = useTransform(away, (d) => Math.min(Math.abs(d), 2.5) * 0.24);
    // The card leans towards the pointer, and light runs over it.
    const px = useMotionValue(0.5), py = useMotionValue(0.5);
    const tiltX = useSpring(useTransform(py, [0, 1], [7, -7]), {stiffness: 260, damping: 22}), tiltY = useSpring(useTransform(px, [0, 1], [-9, 9]), {stiffness: 260, damping: 22});
    // One 3D transform for the place and the lean: WebKitGTK draws a card elsewhere when one is nested in the other.
    const rotateY = useTransform(() => Math.max(-1, Math.min(1, away.get())) * -42 + tiltY.get());
    const sheen = useMotionTemplate`radial-gradient(420px circle at ${useTransform(px, (v) => v * 100)}% ${useTransform(py, (v) => v * 100)}%, rgba(255,255,255,.26), transparent 55%)`;
    const follow = (e: PointerEvent<HTMLElement>) => { const r = e.currentTarget.getBoundingClientRect(); px.set((e.clientX - r.x) / r.width); py.set((e.clientY - r.y) / r.height); };
    const [value, unit] = big(place.points);
    return <motion.div className="card-place" style={{x, z, rotateX: tiltX, rotateY, opacity, zIndex, transformPerspective: 1200}}>
        <motion.button id={`place-${place.id}`} className="card" aria-label={`${place.title}, ${place.place}`} onPointerMove={follow} onPointerLeave={() => { px.set(0.5); py.set(0.5); }}
            onClick={() => onChoose(index, Math.abs(away.get()) < 0.6)} whileTap={{scale: 0.97}} initial={{y: 190, opacity: 0}} animate={{y: 0, opacity: 1}} transition={{...soft, delay: 0.10 + Math.min(index, 6) * 0.06}}>
            <img src={place.thumbnail} alt="" draggable={false} onError={(e) => { e.currentTarget.style.visibility = 'hidden'; }} />
            <span className="card-fade" /><motion.span className="card-sheen" style={{background: sheen}} />
            <motion.span className="card-shade" style={{opacity: shade}} /><span className="card-badge">{place.format}</span>
            <span className="card-text"><b>{place.title}</b><small>{place.place}</small><span className="card-points"><strong>{value}</strong> {unit} {unit ? (navigator.language.startsWith('fr') ? 'de points' : 'points') : t.points}</span></span>
        </motion.button>
    </motion.div>;
}

function Files({onClose}: {onClose: () => void}) {
    const [where, setWhere] = useState<{directory: string; files: FileEntry[]}>();
    const go = async (directory: string) => { const next = await viewer.files(directory); if (next) setWhere(next); };
    useEffect(() => { void go(''); }, []);
    const parent = where?.directory.replace(/[/\\][^/\\]*$/, '') || '/';
    return <Glass radius={30} className="files" initial={{opacity: 0, y: 60, scale: 0.94}} animate={{opacity: 1, y: 0, scale: 1}} exit={{opacity: 0, y: 40, scale: 0.96}} transition={soft} tint={[0.006, 0.010, 0.022, 0.62]}>
        <div className="sheet-title"><button className="round" id="files-up" aria-label={t.back} onClick={() => void go(parent)}><Icon.Up size={18} /></button><h2 className="path">{where?.directory ?? '…'}</h2><button className="round" aria-label={t.close} onClick={onClose}><Icon.Close size={18} /></button></div>
        <div className="file-list">{where?.files.map((f, i) => <motion.button key={f.path} className={f.cloud ? 'cloud' : ''} initial={{opacity: 0, x: -12}} animate={{opacity: 1, x: 0}} transition={{...spring, delay: Math.min(i, 14) * 0.012}} onClick={() => f.cloud ? open(f.path, f.name) : void go(f.path)}>
            {f.cloud ? <Icon.Cloud size={20} /> : <Icon.Folder size={20} />}<span>{f.name}</span><small>{f.size ? bytes(f.size) : ''}</small></motion.button>)}
            {where && where.files.length === 0 && <p className="hint">{t.noFiles}</p>}</div>
    </Glass>;
}

export function Gallery() {
    const {places, files, cloud} = useStore((s) => s);
    const position = useMotionValue(2);
    const [link, setLink] = useState('');
    const drag = useRef<{x: number; at: number; moved: boolean; speed: number; last: number; time: number} | null>(null);
    const settle = (target: number) => animate(position, Math.max(0, Math.min(places.length - 1, Math.round(target))), {type: 'spring', stiffness: 190, damping: 25});
    useEffect(() => {
        const keys = (e: KeyboardEvent) => {
            if (e.target instanceof HTMLInputElement) return;
            if (e.key === 'ArrowRight') settle(position.get() + 1);
            else if (e.key === 'ArrowLeft') settle(position.get() - 1);
            else if (e.key === 'Enter') { const p = places[Math.round(position.get())]; if (p) open(p.uri, p.title); }
        };
        addEventListener('keydown', keys);
        return () => removeEventListener('keydown', keys);
    });
    const choose = (index: number, front: boolean) => {
        if (drag.current?.moved) return;
        if (front) open(places[index].uri, places[index].title);
        else settle(index);
    };
    return <motion.section className="gallery" data-webfront-region="" initial={{opacity: 0}} animate={{opacity: 1}} exit={{opacity: 0, transition: {duration: 0.35}}}>
        <header>
            <motion.div className="brand" initial={{opacity: 0, y: -24}} animate={{opacity: 1, y: 0}} transition={{...soft, delay: 0.05}}><Icon.Cloud size={26} /> ScanForge</motion.div>
            <h1 aria-label={t.tagline}>{[...t.tagline].map((letter, i) => <motion.span key={i} aria-hidden initial={{opacity: 0, y: 46, filter: 'blur(14px)'}} animate={{opacity: 1, y: 0, filter: 'blur(0px)'}} transition={{...soft, delay: 0.10 + i * 0.022}}>{letter === ' ' ? '\u00a0' : letter}</motion.span>)}</h1>
            <motion.p initial={{opacity: 0}} animate={{opacity: 1}} transition={{delay: 0.6, duration: 0.8}}>{t.sub}</motion.p>
        </header>
        <div className="carousel" onWheel={(e) => { const next = position.get() + Math.sign(Math.abs(e.deltaX) > Math.abs(e.deltaY) ? e.deltaX : e.deltaY); settle(next); }}
            onPointerDown={(e) => { drag.current = {x: e.clientX, at: position.get(), moved: false, speed: 0, last: e.clientX, time: e.timeStamp}; }}
            onPointerMove={(e) => {
                const d = drag.current;
                if (!d || !(e.buttons & 1)) return;
                if (Math.abs(e.clientX - d.x) > 6) d.moved = true;
                if (!d.moved) return;
                d.speed = 0.6 * d.speed + 0.4 * (e.clientX - d.last) / Math.max(e.timeStamp - d.time, 1);
                d.last = e.clientX;
                d.time = e.timeStamp;
                position.set(d.at - (e.clientX - d.x) / step);
            }}
            onPointerUp={() => { const d = drag.current; if (d?.moved) { settle(position.get() - d.speed * 0.9); setTimeout(() => { drag.current = null; }, 0); } else drag.current = null; }}>
            {places.map((place, i) => <Card key={place.id} place={place} index={i} position={position} onChoose={choose} />)}
        </div>
        <motion.footer initial={{opacity: 0, y: 50}} animate={{opacity: 1, y: 0}} transition={{...soft, delay: 0.45}}>
            <Glass radius={26} className="link"><Icon.Link size={19} /><input id="link" value={link} placeholder={t.paste} aria-label={t.paste} spellCheck={false} onChange={(e) => setLink(e.target.value)} onKeyDown={(e) => { e.stopPropagation(); if (e.key === 'Enter' && link.trim()) open(link.trim()); }} /></Glass>
            <Glass radius={26} className="file-button"><button id="open-file" onClick={() => set({files: true})}><Icon.Folder size={19} /> {t.openFile}</button></Glass>
            {cloud?.uri && <Glass radius={26} className="file-button"><button id="gallery-close" aria-label={t.close} onClick={() => set({gallery: false})}><Icon.Close size={19} /></button></Glass>}
        </motion.footer>
        <AnimatePresence>{files && <Files onClose={() => set({files: false})} />}</AnimatePresence>
    </motion.section>;
}
