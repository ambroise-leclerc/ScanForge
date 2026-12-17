import {AnimatePresence, motion, type MotionValue, useMotionValue, useSpring, useTransform} from 'motion/react';
import {type PointerEvent, type ReactNode, useEffect, useRef, useState} from 'react';
import {T} from '../bridge';
import {Glass, soft, spring} from '../glass';
import {t} from '../i18n';
import * as Icon from '../icons';
import {onFrame, set, takePicture, toggleSheet, toggleTour, useStore} from '../store';

function Item({id, label, icon, active, pointer, onPress}: {id: string; label: string; icon: ReactNode; active?: boolean; pointer: MotionValue<number>; onPress: () => void}) {
    const element = useRef<HTMLButtonElement>(null);
    const [near, setNear] = useState(false);
    const away = useTransform(pointer, (x) => {
        const r = element.current?.getBoundingClientRect();
        return r && Number.isFinite(x) ? x - r.x - r.width / 2 : 1e4;
    });
    // The window gives the pointer to the scene without a word to the page: the engine says it has it.
    useEffect(() => onFrame((frame) => { if (frame[T.onScene]) setNear(false); }), []);
    const size = useSpring(useTransform(away, (d) => 46 + 22 * Math.exp(-(d * d) / 4200)), {stiffness: 520, damping: 32, mass: 0.35});
    const lift = useTransform(size, (s) => -(s - 46) * 0.55);
    const scale = useTransform(size, (s) => s / 46);
    return <motion.button ref={element} id={id} aria-label={label} aria-pressed={active} className={`dock-item ${active ? 'on' : ''}`} style={{width: size, height: 46, y: lift}}
        onHoverStart={() => setNear(true)} onHoverEnd={() => setNear(false)} onClick={onPress} whileTap={{scale: 0.86}}>
        {active && <motion.span layoutId="dock-active" className="dock-active" transition={spring} />}
        <motion.span className="dock-icon" style={{scale}}>{icon}</motion.span>
        <AnimatePresence>{near && <motion.span className="tip" initial={{opacity: 0, y: 8, scale: 0.9}} animate={{opacity: 1, y: 0, scale: 1}} exit={{opacity: 0, y: 4, scale: 0.95}} transition={spring}>{label}</motion.span>}</AnimatePresence>
    </motion.button>;
}

export function Dock() {
    const pointer = useMotionValue(Number.POSITIVE_INFINITY);
    const {sheet, touring, gallery} = useStore((s) => s);
    useEffect(() => onFrame((frame) => { if (frame[T.onScene]) pointer.set(Number.POSITIVE_INFINITY); }), [pointer]);
    return <Glass radius={27} className="dock" refraction={26} initial={{y: 120, opacity: 0}} animate={{y: 0, opacity: 1}} exit={{y: 120, opacity: 0}} transition={soft}
        onPointerMove={(e: PointerEvent) => pointer.set(e.clientX)} onPointerLeave={() => pointer.set(Number.POSITIVE_INFINITY)} role="toolbar">
        <Item id="dock-explore" label={t.explore} icon={<Icon.Explore />} active={gallery} pointer={pointer} onPress={() => set({gallery: true, sheet: null})} />
        <span className="dock-line" />
        <Item id="dock-colours" label={t.colours} icon={<Icon.Colours />} active={sheet === 'colours'} pointer={pointer} onPress={() => toggleSheet('colours')} />
        <Item id="dock-light" label={t.light} icon={<Icon.Light />} active={sheet === 'light'} pointer={pointer} onPress={() => toggleSheet('light')} />
        <Item id="dock-slice" label={t.slice} icon={<Icon.Slice />} active={sheet === 'slice'} pointer={pointer} onPress={() => toggleSheet('slice')} />
        <Item id="dock-measure" label={t.measure} icon={<Icon.Measure />} active={sheet === 'measure'} pointer={pointer} onPress={() => toggleSheet('measure')} />
        <Item id="dock-views" label={t.views} icon={<Icon.Views />} active={sheet === 'views'} pointer={pointer} onPress={() => toggleSheet('views')} />
        <span className="dock-line" />
        <Item id="dock-tour" label={touring ? t.stop : t.tour} icon={touring ? <Icon.Stop /> : <Icon.Play />} active={touring} pointer={pointer} onPress={toggleTour} />
        <Item id="dock-picture" label={t.picture} icon={<Icon.Picture />} pointer={pointer} onPress={() => void takePicture()} />
    </Glass>;
}
