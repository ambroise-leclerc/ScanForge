import {motion, useMotionValue, useSpring, useTransform} from 'motion/react';
import {type KeyboardEvent, type PointerEvent, useEffect, useRef} from 'react';
import {spring} from '../glass';

/// A slider one grabs anywhere: the bar swells under the finger, the value follows with a little weight.
export function Slider({id, label, value, low, high, onChange, show}: {id: string; label: string; value: number; low: number; high: number; onChange: (value: number) => void; show?: (value: number) => string}) {
    const bar = useRef<HTMLDivElement>(null);
    const part = useMotionValue((value - low) / (high - low));
    const eased = useSpring(part, {stiffness: 700, damping: 45});
    const width = useTransform(eased, (p) => `${Math.max(0, Math.min(1, p)) * 100}%`);
    useEffect(() => { part.set((value - low) / (high - low)); }, [value, low, high, part]);
    const at = (e: PointerEvent) => {
        const r = bar.current!.getBoundingClientRect();
        onChange(low + Math.max(0, Math.min(1, (e.clientX - r.x) / r.width)) * (high - low));
    };
    const keys = (e: KeyboardEvent) => {
        const step = {ArrowRight: 0.05, ArrowUp: 0.05, ArrowLeft: -0.05, ArrowDown: -0.05}[e.key];
        if (!step) return;
        e.preventDefault();
        e.stopPropagation();
        onChange(Math.max(low, Math.min(high, value + step * (high - low))));
    };
    return <div className="slider">
        <div className="slider-head"><span>{label}</span><output>{show ? show(value) : `${Math.round((value - low) / (high - low) * 100)}`}</output></div>
        <motion.div ref={bar} id={id} className="slider-bar" role="slider" tabIndex={0} aria-label={label} aria-valuemin={low} aria-valuemax={high} aria-valuenow={Number(value.toFixed(2))} whileHover={{scaleY: 1.25}} whileTap={{scaleY: 1.6}} transition={spring}
            onKeyDown={keys} onPointerDown={(e: PointerEvent<HTMLDivElement>) => { e.currentTarget.setPointerCapture(e.pointerId); at(e); }} onPointerMove={(e: PointerEvent<HTMLDivElement>) => { if (e.buttons & 1) at(e); }}>
            <motion.div className="slider-fill" style={{width}} />
        </motion.div>
    </div>;
}

/// Two ends on one bar, for the slice.
export function Range({low, high, background, onChange}: {low: number; high: number; background: string; onChange: (low: number, high: number) => void}) {
    const bar = useRef<HTMLDivElement>(null);
    const grabbed = useRef<'low' | 'high' | 'both' | null>(null);
    const from = useRef({at: 0, low, high});
    const part = (e: PointerEvent) => { const r = bar.current!.getBoundingClientRect(); return Math.max(0, Math.min(1, 1 - (e.clientY - r.y) / r.height)); };
    const move = (e: PointerEvent) => {
        const p = part(e);
        if (grabbed.current === 'low') onChange(Math.min(p, high - 0.02), high);
        else if (grabbed.current === 'high') onChange(low, Math.max(p, low + 0.02));
        else if (grabbed.current === 'both') {
            const size = from.current.high - from.current.low, next = Math.max(0, Math.min(1 - size, from.current.low + p - from.current.at));
            onChange(next, next + size);
        }
    };
    return <div ref={bar} className="range" style={{background}} id="slice-range" role="group"
        onPointerDown={(e) => {
            e.currentTarget.setPointerCapture(e.pointerId);
            const p = part(e);
            grabbed.current = Math.abs(p - low) < 0.06 || p < low ? 'low' : Math.abs(p - high) < 0.06 || p > high ? 'high' : 'both';
            from.current = {at: p, low, high};
            move(e);
        }} onPointerMove={(e) => { if (e.buttons & 1) move(e); }} onPointerUp={() => { grabbed.current = null; }}>
        <div className="range-off" style={{top: 0, height: `${(1 - high) * 100}%`}} /><div className="range-off" style={{bottom: 0, height: `${low * 100}%`}} />
        <div className="range-on" style={{bottom: `${low * 100}%`, top: `${(1 - high) * 100}%`}}><i /><i /></div>
    </div>;
}
