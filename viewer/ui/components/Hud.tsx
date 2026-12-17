import {AnimatePresence, motion} from 'motion/react';
import {useEffect, useRef, useState} from 'react';
import {T, viewer} from '../bridge';
import {Glass, soft, spring} from '../glass';
import {decimal, length, t} from '../i18n';
import * as Icon from '../icons';
import {onFrame, set, useStore} from '../store';

/// The compass, the scale and the coordinates under the pointer: written at each frame, without React.
export function Navigator() {
    const rose = useRef<SVGGElement>(null), horizon = useRef<SVGEllipseElement>(null), bar = useRef<HTMLDivElement>(null), scale = useRef<HTMLSpanElement>(null), place = useRef<HTMLDivElement>(null);
    useEffect(() => onFrame((f) => {
        const squash = Math.max(0.22, Math.sin(Math.max(f[T.pitch], 0.1)));
        rose.current?.setAttribute('transform', `translate(40 40) scale(1 ${squash}) rotate(${(f[T.yaw] * 180 / Math.PI - 90)})`);
        horizon.current?.setAttribute('ry', String(31 * squash));
        const per = f[T.metresPerPixel];
        if (per > 0 && bar.current && scale.current) {
            const most = per * 110, power = 10 ** Math.floor(Math.log10(most)), round = [5, 2, 1].map((k) => k * power).find((v) => v <= most) ?? power;
            bar.current.style.width = `${round / per}px`;
            scale.current.textContent = round >= 1000 ? `${round / 1000} km` : round >= 1 ? `${round} m` : `${Math.round(round * 100)} cm`;
        }
        if (place.current) {
            place.current.style.opacity = f[T.hover] ? '1' : '0';
            if (f[T.hover]) place.current.textContent = `${decimal(f[T.x], 2)}   ${decimal(f[T.y], 2)}   ${decimal(f[T.z], 2)}`;
        }
    }), []);
    return <>
        <motion.div className="compass" initial={{opacity: 0, scale: 0.7}} animate={{opacity: 1, scale: 1}} exit={{opacity: 0, scale: 0.7}} transition={soft}>
            <Glass radius={40} className="compass-glass" refraction={30}><motion.button id="compass" aria-label={t.north} whileTap={{scale: 0.9}} onClick={() => void viewer.viewpoint('north')}>
                <svg width="80" height="80" viewBox="0 0 80 80"><ellipse ref={horizon} cx="40" cy="40" rx="31" ry="31" fill="none" stroke="rgba(255,255,255,.28)" />
                    <g ref={rose}>{Array.from({length: 24}, (_, i) => <line key={i} x1="0" y1="-31" x2="0" y2={i % 6 ? -28 : -25} stroke="rgba(255,255,255,.55)" strokeWidth={i % 6 ? 1 : 2} transform={`rotate(${i * 15})`} />)}<path d="M0-22 6 2 0-2-6 2z" fill="var(--accent)" /><path d="M0 22 6-2 0 2-6-2z" fill="rgba(255,255,255,.5)" /></g></svg></motion.button></Glass>
        </motion.div>
        <div className="scale"><span ref={scale} /><div ref={bar} /></div>
        <div ref={place} className="coordinates" />
    </>;
}

/// The figures of the measures: the engine draws the lines in the scene, the page writes on them.
export function Labels() {
    const root = useRef<HTMLDivElement>(null);
    useEffect(() => onFrame((f) => {
        const host = root.current;
        if (!host) return;
        const count = (f.length - T.labels) / 5;
        let used = 0;
        for (let i = 0; i < count; ++i) {
            const at = T.labels + i * 5, kind = f[at + 4];
            if (kind === 0 || !f[at + 2]) continue;
            const label = (host.children[used] ?? host.appendChild(document.createElement('span'))) as HTMLElement;
            label.className = `label kind-${kind}`;
            label.style.transform = `translate(${f[at]}px, ${f[at + 1]}px) translate(-50%, ${kind === 2 ? '-190%' : '-50%'})`;
            label.textContent = kind === 2 ? `Σ ${length(f[at + 3])}` : kind === 3 ? `↕ ${length(f[at + 3])}` : length(f[at + 3]);
            ++used;
        }
        while (host.children.length > used) host.lastChild!.remove();
    }), []);
    return <div ref={root} className="labels" />;
}

export function Toasts() {
    const toasts = useStore((s) => s.toasts);
    return <div className="toasts" role="log"><AnimatePresence mode="popLayout">{toasts.map((item) => <Glass layout key={item.id} radius={20} className={`toast ${item.kind}`} initial={{opacity: 0, x: 80, scale: 0.9}} animate={{opacity: 1, x: 0, scale: 1}} exit={{opacity: 0, x: 80, scale: 0.9}} transition={soft}>
        {item.kind === 'picture' ? <><Icon.Picture size={20} /><div><b>{t.saved}</b><small>{item.text}</small></div></> : <div><small>{item.text}</small></div>}</Glass>)}</AnimatePresence></div>;
}

export function Flash() {
    const flash = useStore((s) => s.flash);
    return <AnimatePresence>{flash > 0 && <motion.div key={flash} className="flash" initial={{opacity: 0.85}} animate={{opacity: 0}} transition={{duration: 0.7, ease: 'easeOut'}} />}</AnimatePresence>;
}

export function Help() {
    const help = useStore((s) => s.help);
    return <AnimatePresence>{help && <motion.div className="help-back" data-webfront-region="" initial={{opacity: 0}} animate={{opacity: 1}} exit={{opacity: 0}} onClick={() => set({help: false})}>
        <Glass radius={32} className="help" initial={{scale: 0.9, y: 30}} animate={{scale: 1, y: 0}} exit={{scale: 0.94, y: 20}} transition={soft}><h2>{t.help}</h2><dl>{t.keys.map(([key, what], i) => <motion.div key={key} initial={{opacity: 0, x: -14}} animate={{opacity: 1, x: 0}} transition={{...spring, delay: i * 0.02}}><dt>{key}</dt><dd>{what}</dd></motion.div>)}</dl></Glass>
    </motion.div>}</AnimatePresence>;
}

/// A word on what was just opened, in large letters over the scene, for the time of the flight.
export function Arrival() {
    const cloud = useStore((s) => s.cloud), gallery = useStore((s) => s.gallery), places = useStore((s) => s.places);
    const [shown, setShown] = useState<string | null>(null);
    useEffect(() => {
        if (!cloud?.uri) return;
        setShown(cloud.uri);
        const timer = setTimeout(() => setShown(null), 5200);
        return () => clearTimeout(timer);
    }, [cloud?.uri]);
    const place = places.find((p) => p.uri === cloud?.uri);
    return <AnimatePresence>{shown && cloud && !gallery && <motion.div key={shown} className="arrival" initial={{opacity: 0}} animate={{opacity: 1}} exit={{opacity: 0, filter: 'blur(16px)', transition: {duration: 0.9}}}>
        <motion.small initial={{opacity: 0, letterSpacing: '.6em'}} animate={{opacity: 1, letterSpacing: '.28em'}} transition={{duration: 1.4, ease: [0.16, 1, 0.3, 1]}}>{place?.place ?? cloud.format}</motion.small>
        <motion.h2 initial={{y: 40, opacity: 0, filter: 'blur(18px)'}} animate={{y: 0, opacity: 1, filter: 'blur(0px)'}} transition={{duration: 1.1, ease: [0.16, 1, 0.3, 1], delay: 0.15}}>{cloud.title}</motion.h2>
        <motion.p initial={{opacity: 0}} animate={{opacity: 1}} transition={{duration: 1, delay: 0.7}}>{place?.description}</motion.p>
    </motion.div>}</AnimatePresence>;
}
