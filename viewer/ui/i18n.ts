// Two languages, the one of the system. Everything the interface says is here.
const en = {
    tagline: 'What shall we explore?', sub: 'Open surveys, streamed point by point.', openFile: 'Open a file', paste: 'Paste a link: COPC, EPT, 3D Tiles, Potree…', explore: 'Explore', points: 'points',
    colours: 'Colours', light: 'Light', slice: 'Slice', measure: 'Measure', views: 'Views', tour: 'Tour', picture: 'Picture', stop: 'Stop', close: 'Close', back: 'Back',
    modes: ['True colour', 'Height', 'Intensity', 'Classes', 'Returns', 'Flight lines', 'Detail', 'Relief'],
    palettes: ['Alpine', 'Turbo', 'Viridis', 'Magma', 'Aurora', 'Grey', 'Ice & fire', 'Ember'], themes: ['Midnight', 'Dawn', 'Daylight', 'Void', 'Nebula'],
    relief: 'Relief', haze: 'Haze', glow: 'Glow', miniature: 'Miniature', size: 'Point size', saturation: 'Saturation', rotation: 'Rotation', reset: 'Reset',
    distance: 'Distance', heightTool: 'Height', undo: 'Undo', clear: 'Clear', measureHint: 'Click on the cloud. Double-click to end a line.', heightHint: 'Click two points: their difference in height appears.',
    sliceHint: 'Cut through the cloud, from the ground to the top.', whole: 'Whole', ground: 'Ground', middle: 'Middle', top: 'Top',
    overview: 'Overview', all: 'Everything', above: 'From above', north: 'Facing north', low: 'Low', budget: 'Points drawn at most', million: 'M',
    drawn: 'On screen', resident: 'In memory', memory: 'Video memory', network: 'Network', detailStat: 'Finest detail', gpu: 'GPU per frame', device: 'Card', surface: 'Surface', freeze: 'Block the page for 2 s',
    freezeHint: 'The JavaScript stops; the engine does not notice.', frozen: 'JavaScript is blocked: turn the scene', idle: 'still', saved: 'Picture saved', hideUi: 'Hide the interface', help: 'Shortcuts', noFiles: 'No point cloud here',
    stages: {open: 'Opening', catalogue: 'Reading the index', read: 'Reading', decode: 'Decoding', index: 'Building the octree'} as Record<string, string>,
    keys: [['Drag', 'Turn around the point you grab'], ['Right drag', 'Move'], ['Wheel', 'Go towards the pointer'], ['Double-click', 'Fly to a point'], ['W A S D', 'Walk'], ['1 – 8', 'Colours'], ['Space', 'Tour'],
        ['E', 'Gallery'], ['M', 'Measure'], ['P', 'Picture'], ['O', 'Overview'], ['F', 'Full screen'], ['H', 'Hide the interface']],
    classes: {0: 'Never classified', 1: 'Unclassified', 2: 'Ground', 3: 'Low vegetation', 4: 'Medium vegetation', 5: 'High vegetation', 6: 'Buildings', 7: 'Noise', 9: 'Water', 10: 'Rail', 11: 'Road', 14: 'Wire', 15: 'Pylon', 17: 'Bridge', 18: 'High noise',
        20: 'Ignored ground', 64: 'Permanent structures', 65: 'Artefacts', 66: 'Virtual points', 67: 'Other buildings'} as Record<number, string>,
    classN: 'Class',
};
const fr: typeof en = {
    tagline: 'Qu’explorons-nous ?', sub: 'Des relevés ouverts, diffusés point par point.', openFile: 'Ouvrir un fichier', paste: 'Collez un lien : COPC, EPT, 3D Tiles, Potree…', explore: 'Explorer', points: 'points',
    colours: 'Couleurs', light: 'Lumière', slice: 'Coupe', measure: 'Mesure', views: 'Vues', tour: 'Visite', picture: 'Photo', stop: 'Arrêter', close: 'Fermer', back: 'Retour',
    modes: ['Couleurs réelles', 'Altitude', 'Intensité', 'Classes', 'Retours', 'Lignes de vol', 'Niveaux', 'Relief'],
    palettes: ['Alpes', 'Turbo', 'Viridis', 'Magma', 'Aurore', 'Gris', 'Glace et feu', 'Braise'], themes: ['Minuit', 'Aube', 'Plein jour', 'Vide', 'Nébuleuse'],
    relief: 'Relief', haze: 'Brume', glow: 'Lueur', miniature: 'Miniature', size: 'Taille des points', saturation: 'Saturation', rotation: 'Rotation', reset: 'Réinitialiser',
    distance: 'Distance', heightTool: 'Hauteur', undo: 'Annuler', clear: 'Effacer', measureHint: 'Cliquez sur le nuage. Double-cliquez pour finir une ligne.', heightHint: 'Cliquez deux points : leur différence de hauteur s’affiche.',
    sliceHint: 'Coupez le nuage, du sol au sommet.', whole: 'Entier', ground: 'Sol', middle: 'Milieu', top: 'Sommet',
    overview: 'Départ', all: 'Tout voir', above: 'Du dessus', north: 'Face au nord', low: 'Rasante', budget: 'Points affichés au plus', million: 'M',
    drawn: 'À l’écran', resident: 'En mémoire', memory: 'Mémoire vidéo', network: 'Réseau', detailStat: 'Détail le plus fin', gpu: 'GPU par image', device: 'Carte', surface: 'Étendue', freeze: 'Bloquer la page 2 s',
    freezeHint: 'Le JavaScript s’arrête ; le moteur ne s’en aperçoit pas.', frozen: 'JavaScript bloqué : tournez la scène', idle: 'au repos', saved: 'Photo enregistrée', hideUi: 'Masquer l’interface', help: 'Raccourcis', noFiles: 'Aucun nuage de points ici',
    stages: {open: 'Ouverture', catalogue: 'Lecture de l’index', read: 'Lecture', decode: 'Décodage', index: 'Construction de l’octree'},
    keys: [['Glisser', 'Tourner autour du point saisi'], ['Glisser à droite', 'Déplacer'], ['Molette', 'Aller vers le pointeur'], ['Double-clic', 'Voler vers un point'], ['Z Q S D', 'Se déplacer'], ['1 – 8', 'Couleurs'], ['Espace', 'Visite'],
        ['E', 'Galerie'], ['M', 'Mesure'], ['P', 'Photo'], ['O', 'Départ'], ['F', 'Plein écran'], ['H', 'Masquer l’interface']],
    classes: {0: 'Jamais classé', 1: 'Non classé', 2: 'Sol', 3: 'Végétation basse', 4: 'Végétation moyenne', 5: 'Végétation haute', 6: 'Bâtiments', 7: 'Bruit', 9: 'Eau', 10: 'Rail', 11: 'Route', 14: 'Câble', 15: 'Pylône', 17: 'Pont', 18: 'Bruit haut',
        20: 'Sol ignoré', 64: 'Sursol pérenne', 65: 'Artefacts', 66: 'Points virtuels', 67: 'Divers bâti'},
    classN: 'Classe',
};
export const french = (navigator.languages?.[0] ?? navigator.language ?? 'en').toLowerCase().startsWith('fr');
export const t = french ? fr : en;
document.documentElement.lang = french ? 'fr' : 'en';
const locale = french ? 'fr-FR' : 'en-GB';

const plain = new Intl.NumberFormat(locale, {maximumFractionDigits: 1});
const whole = new Intl.NumberFormat(locale, {maximumFractionDigits: 0});
export const number = (v: number) => whole.format(v);
/// 113 245 748 447 -> "113,2 milliards"
export const big = (v: number): [string, string] =>
    v >= 1e9 ? [plain.format(v / 1e9), french ? (v >= 2e9 ? 'milliards' : 'milliard') : 'billion'] : v >= 1e6 ? [plain.format(v / 1e6), french ? (v >= 2e6 ? 'millions' : 'million') : 'million'] : [whole.format(v), ''];
export const length = (m: number) => Math.abs(m) >= 10000 ? `${plain.format(m / 1000)} km` : Math.abs(m) >= 100 ? `${plain.format(m)} m` : Math.abs(m) >= 1 ? `${m.toLocaleString(locale, {maximumFractionDigits: 2, minimumFractionDigits: 2})} m` : `${plain.format(m * 100)} cm`;
export const bytes = (v: number) => v >= 1e9 ? `${plain.format(v / 1e9)} ${french ? 'Go' : 'GB'}` : v >= 1e6 ? `${plain.format(v / 1e6)} ${french ? 'Mo' : 'MB'}` : `${whole.format(v / 1e3)} ${french ? 'ko' : 'kB'}`;
export const decimal = (v: number, digits: number) => v.toLocaleString(locale, {minimumFractionDigits: digits, maximumFractionDigits: digits});
