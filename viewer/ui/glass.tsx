import {motion, type HTMLMotionProps} from 'motion/react';
import {type Ref, useCallback, useRef} from 'react';
import {viewer} from './bridge';

// The panels of the page are transparent. What shows behind them is the scene itself, that the Vulkan engine bends and blurs
// under their outline: at each frame of the page, where they are goes to the engine as one typed array.
export interface GlassShape { radius: number; blur?: number; refraction?: number; tint?: [number, number, number, number] }
const panels = new Map<HTMLElement, GlassShape>();
const stride = 12;
let sent = new Float32Array(0), busy = false, refreshRegions = () => {};
export const onPanelsMoved = (handler: () => void) => { refreshRegions = handler; };

const opacityOf = (element: HTMLElement) => {
    let opacity = 1;
    for (let node: HTMLElement | null = element; node && node !== document.body; node = node.parentElement) opacity *= Number(getComputedStyle(node).opacity);
    return opacity;
};
const measure = () => {
    requestAnimationFrame(measure);
    if (busy) return;
    const values: number[] = [];
    for (const [element, shape] of panels) {
        const r = element.getBoundingClientRect();
        const opacity = opacityOf(element);
        if (r.width < 2 || r.height < 2 || opacity < 0.01 || values.length >= 32 * stride) continue;
        const [red, green, blue, strength] = shape.tint ?? [0.006, 0.010, 0.022, 0.42];
        values.push(r.x, r.y, r.width, r.height, Math.min(shape.radius, r.height / 2), shape.blur ?? 1, shape.refraction ?? 22, opacity, red, green, blue, strength);
    }
    const next = new Float32Array(values);
    if (next.length === sent.length && next.every((v, i) => Math.abs(v - sent[i]) < 0.01)) return;
    sent = next;
    busy = true;  // the next measure waits for the answer: the latest position wins, none queues
    void viewer.panels(next).finally(() => { busy = false; });
    refreshRegions();
};
export const startGlass = () => { requestAnimationFrame(measure); };

type Props = HTMLMotionProps<'div'> & GlassShape & {region?: boolean; innerRef?: Ref<HTMLDivElement>};
export function Glass({radius, blur, refraction, tint, region = true, innerRef, style, className = '', ...rest}: Props) {
    const held = useRef<HTMLDivElement | null>(null);
    const attach = useCallback((element: HTMLDivElement | null) => {
        if (held.current) panels.delete(held.current);
        held.current = element;
        if (element) panels.set(element, {radius, blur, refraction, tint});
        if (typeof innerRef === 'function') innerRef(element);
        else if (innerRef) innerRef.current = element;
    }, [radius, blur, refraction, tint, innerRef]);
    return <motion.div ref={attach} className={`glass ${className}`} style={{borderRadius: radius, ...style}} {...(region ? {'data-webfront-region': ''} : {})} {...rest} />;
}

export const spring = {type: 'spring', stiffness: 420, damping: 34, mass: 0.9} as const;
export const soft = {type: 'spring', stiffness: 210, damping: 26} as const;
