import type {ReactNode} from 'react';

const icon = (content: ReactNode) => function Icon({size = 24}: {size?: number}) {
    return <svg width={size} height={size} viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth={1.7} strokeLinecap="round" strokeLinejoin="round" aria-hidden>{content}</svg>;
};
const dot = (cx: number, cy: number, r = 1.1) => <circle key={`${cx}-${cy}`} cx={cx} cy={cy} r={r} fill="currentColor" stroke="none" />;
export const Explore = icon(<><circle cx="12" cy="12" r="8.6" /><path d="m15.4 8.6-2 4.8-4.8 2 2-4.8z" /></>);
export const Colours = icon(<><path d="M12 3.4a8.6 8.6 0 1 0 0 17.2c1.3 0 1.9-.9 1.9-1.8 0-1.3-1.2-1.5-1.2-2.7 0-1 .8-1.7 1.9-1.7h2.1a3.9 3.9 0 0 0 3.9-3.9c0-4-3.9-7.100-8.6-7.100Z" />{dot(7.8, 11.6)}{dot(10, 7.900)}{dot(14.4, 7.700)}</>);
export const Light = icon(<><circle cx="12" cy="12" r="3.9" /><path d="M12 3v1.6M12 19.400V21M3 12h1.600M19.400 12H21M5.640 5.640l1.130 1.130M17.230 17.230l1.130 1.130M5.640 18.360l1.130-1.130M17.230 6.770l1.130-1.130" /></>);
export const Slice = icon(<><path d="m12 3.600 8.400 4.200L12 12 3.600 7.800z" /><path d="m3.600 12 8.400 4.200 8.400-4.200" opacity=".65" /><path d="m3.600 16.200 8.400 4.200 8.400-4.200" opacity=".35" /></>);
export const Measure = icon(<><rect x="1.900" y="8.200" width="20.200" height="7.600" rx="1.800" transform="rotate(-45 12 12)" /><path d="m8.100 12.400 1.700 1.700M10.800 9.700l2.400 2.400M13.500 7l1.700 1.700" /></>);
export const Views = icon(<><path d="m12 3.200 7.700 4.400v8.800L12 20.800l-7.700-4.400V7.600z" /><path d="M12 12 4.500 7.700M12 12l7.500-4.300M12 12v8.600" /></>);
export const Play = icon(<path d="M8 5.300v13.400a.8.8 0 0 0 1.200.7l10.800-6.700a.8.8 0 0 0 0-1.400L9.200 4.600A.8.8 0 0 0 8 5.300Z" />);
export const Stop = icon(<rect x="6.600" y="6.600" width="10.800" height="10.800" rx="2.200" />);
export const Picture = icon(<><path d="M4 8.800a2 2 0 0 1 2-2h1.700l1.100-1.800a1.200 1.200 0 0 1 1-.6h4.400a1.200 1.200 0 0 1 1 .6l1.100 1.800H18a2 2 0 0 1 2 2v7.600a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2z" /><circle cx="12" cy="12.500" r="3.300" /></>);
export const Folder = icon(<path d="M3.500 7.200a2 2 0 0 1 2-2h3.700l2 2.200h7.300a2 2 0 0 1 2 2v7.400a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z" />);
export const Cloud = icon(<>{[[12, 5], [8, 7.500], [16, 7.500], [5, 11.500], [10, 11], [14, 11], [19, 11.500], [7, 15.500], [12, 15], [17, 15.500], [9.500, 19], [14.500, 19]].map(([x, y]) => dot(x, y, 1.250))}</>);
export const Up = icon(<path d="m6.500 14.500 5.500-5.500 5.500 5.500" />);
export const Close = icon(<path d="m6.500 6.500 11 11M17.500 6.500l-11 11" />);
export const Link = icon(<><path d="M10.300 13.700a3.600 3.600 0 0 0 5.100 0l2.800-2.800a3.600 3.600 0 0 0-5.100-5.100l-1 1" /><path d="M13.700 10.300a3.600 3.600 0 0 0-5.100 0l-2.800 2.800a3.600 3.600 0 0 0 5.100 5.100l1-1" /></>);
export const Undo = icon(<><path d="M8.500 5.500 4.500 9.500l4 4" /><path d="M4.500 9.500h9.200a5 5 0 0 1 0 10H10" /></>);
export const Trash = icon(<path d="M5 7h14M9.500 7V5.200a1 1 0 0 1 1-1h3a1 1 0 0 1 1 1V7M7 7l.8 11a1.600 1.600 0 0 0 1.600 1.500h5.200a1.600 1.600 0 0 0 1.600-1.500L17 7" />);
export const Help = icon(<><circle cx="12" cy="12" r="8.600" /><path d="M9.700 9.600a2.400 2.400 0 1 1 3.500 2.200c-.8.400-1.200.9-1.200 1.700" />{dot(12, 16.300, 1)}</>);
