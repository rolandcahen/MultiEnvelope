# Multi Envelope

Enveloppe de volume **relative** dessinée en Break Point Functions (BPF), pour fichiers multicanaux (VST3 / AU).
Construit sur le même modèle que Cross Matrix (JUCE 8, CMake). Pensé pour un usage **hors temps réel, destructif** (AudioSuite via Blue Cat Audio Patchwork dans Pro Tools), mais fonctionne aussi en insert.

- **Une enveloppe globale** appliquée à tous les canaux, **plus une enveloppe par canal**. Le plug-in prend le nombre de canaux de la piste (1 à 16 ; entrée = sortie).
- Les enveloppes sont relatives au volume nominal : 0 dB = inchangé. Globale et canal **s'additionnent en dB** (globale −3 dB + canal +6 dB = +3 dB).
- **Plage de l'enveloppe** réglable : par défaut **−36 / +24 dB** (de −120 à −6 dB pour le bas, de 0 à +48 dB pour le haut).
- **Plancher = silence** (activé par défaut) : un point posé tout en bas vaut −∞. Les segments qui partent du silence ou qui y arrivent sont interpolés en amplitude, ce qui donne des fondus naturels. Les autres segments sont interpolés en dB (courbe *Linéaire dB*) ou en S (courbe *Douce*).
- **Volume d'entrée** et **volume de sortie** (−48 à +24 dB).
- **Voyant de clip par canal** (sortie > 0 dBFS) avec la crête maintenue, plus la **crête prévue** calculée à partir de la forme d'onde capturée, avant même le rendu.
- **Forme d'onde de la sélection sous l'enveloppe** : en pâle le signal d'origine, en bleu le signal traité, en rouge les zones qui écrêteront.

## Téléchargement

Les plug-ins compilés pour macOS (VST3 et AU, binaire universel Apple Silicon + Intel, macOS 11 ou plus récent) sont dans les **[Releases](https://github.com/rolandcahen/MultiEnvelope/releases/latest)** du dépôt : téléchargez `MultiEnvelope-<version>-macOS.zip`, puis copiez `Multi Envelope.vst3` dans `~/Library/Audio/Plug-Ins/VST3/` et `Multi Envelope.component` dans `~/Library/Audio/Plug-Ins/Components/`.

Les plug-ins ne sont pas notarisés. Si macOS les bloque après téléchargement :

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Multi Envelope.vst3" ~/Library/Audio/Plug-Ins/Components/"Multi Envelope.component"
```

Sur le Mac où ils sont compilés, les builds se trouvent dans `build/MultiEnvelope_artefacts/Release/VST3` et `build/MultiEnvelope_artefacts/Release/AU` (dossier exclu de git), et sont copiés automatiquement dans `~/Library/Audio/Plug-Ins`.

## Installation

Déjà compilé et installé :

- `~/Library/Audio/Plug-Ins/VST3/Multi Envelope.vst3`
- `~/Library/Audio/Plug-Ins/Components/Multi Envelope.component`

Dans Patchwork, relancez un scan des plug-ins, puis choisissez **RolandCahen › Multi Envelope**.

Pour recompiler :

```bash
cd ~/Developer/MultiEnvelope && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j 10
```

## Comment le plug-in situe l'enveloppe sur la sélection

Un plug-in ne connaît pas la sélection de l'hôte. Multi Envelope cale donc l'enveloppe sur une **durée** : le temps 0 correspond au début du rendu, et la fin de l'enveloppe arrive après cette durée.

1. **Capture** : à l'ouverture, la capture est **déjà armée** (bouton *Armé (auto)*) ; il suffit de lancer la préécoute de la sélection. Le premier tracé d'enveloppe annule cet armement automatique ; un état restauré (session, ou instance de rendu créée par l'hôte) qui contient une capture ou des enveloppes dessinées ne réarme pas. Pour recapturer, cliquez sur **● Capturer la sélection**. Le bouton passe à *Armé*. Lancez ensuite la préécoute (Audition, AudioSuite *Preview*) ou la lecture de la sélection : le plug-in enregistre un aperçu de la forme d'onde de chaque canal et mesure la durée exacte. La capture s'arrête toute seule au départ suivant, à l'arrêt du transport, quand la préécoute repart au début (boucle), ou quand vous cliquez sur **■ Arrêter**. L'enveloppe s'applique aussi pendant la capture : un rendu lancé alors que la capture est armée est donc correct.
2. **Dessin** : dessinez les enveloppes sur la forme d'onde.
3. **Rendu** : lancez le rendu AudioSuite (*Render*). L'enveloppe démarre au début du rendu.

Sans capture, vous pouvez saisir la **Durée** à la main (en secondes, ou au format `m:ss`).

**Temps** :
- *Depuis le début du rendu* (par défaut) : un compteur interne est remis à zéro à chaque nouveau départ. Un départ est détecté au lancement du traitement, à la remise à zéro par l'hôte, quand le transport démarre, quand la position de l'hôte saute (préécoute en boucle), ou après plus de 0,4 s sans audio. Le bouton **↺ Début** force un retour au début.
- *Timeline de l'hôte* : pendant que le transport joue, l'enveloppe suit la position de la session, à partir de l'endroit où la capture a commencé (utile en insert, en temps réel). Quand le transport est arrêté — c'est le cas pendant *Appliquer* dans Audition, qui annonce alors une position figée —, le plug-in revient au compteur interne. Une position que l'hôte ne met pas à jour à chaque bloc est extrapolée.

Dans Pro Tools, rendez la sélection d'un seul tenant (traitement *Entire selection* et fichier continu), pas clip par clip : sinon l'enveloppe repartirait au début de chaque clip.

### Adobe Audition (éditeur de forme d'onde)

Ouvrez Multi Envelope sur la sélection d'un fichier multicanal, lancez la préécoute de l'effet : la durée et la forme d'onde sont capturées. Arrêtez, dessinez, puis cliquez sur *Appliquer*.

### Journal de diagnostic

**Fichier ▾ › Journal de diagnostic** écrit dans `~/Documents/Multi Envelope Presets/Multi Envelope diagnostic.txt` ce que l'hôte transmet à chaque bloc : temps réel ou non, transport, position, boucle, tempo, les départs détectés (`START reason=…`) avec les réglages utilisés (plage, volumes, durée, enveloppes), la crête de sortie de chaque bloc, et le numéro de l'instance (`#1`, `#2`…) : on voit ainsi si l'hôte rend le son avec une autre instance que celle affichée. Une fois activé, le journal reste actif pour toutes les nouvelles instances jusqu'à ce qu'on le désactive. C'est utile pour vérifier comment un hôte (Audition, Patchwork…) fait sa préécoute et son rendu. **Montrer le journal dans le Finder** ouvre le fichier.

## Édition des enveloppes

Deux vues :

- **Globale** : la forme d'onde de chaque canal est empilée, et l'enveloppe globale (orange) couvre toute la hauteur.
- **Globale + canaux** : une piste pour la globale, puis une piste par canal (vert), avec la globale rappelée en pointillés.

| Geste | Effet |
|---|---|
| Clic dans le vide | Ajoute un point et permet de le déplacer |
| Glisser un point | Le déplace, sans dépasser ses voisins. Aimant sur 0 dB ; Cmd le désactive |
| Maj + glisser | Réglage fin en dB, sans bouger le point dans le temps |
| Cmd + glisser dans le vide | Dessin libre |
| Double-clic, Alt-clic ou Suppr sur un point | Supprime le point. Sur une extrémité, le double-clic la remet à 0 dB |
| Clic droit sur un point | Valeurs : +12 … −24 dB, silence, supprimer |
| Clic droit dans le vide ou sur l'en-tête | Remise à 0 dB, copier / coller, copier vers tous les canaux, fondu d'entrée ou de sortie (10 %), inverser, tout remettre à 0 |
| Cmd-Z / Cmd-Maj-Z | Annuler / rétablir (40 niveaux) |
| Bouton **Tout à 0 dB** | Remet la globale et toutes les enveloppes de canal à 0 dB (annulable) |

**Fichier ▾** enregistre et ouvre des jeux d'enveloppes (`.menv`, dans `~/Documents/Multi Envelope Presets`).
Les enveloppes, la durée et l'aperçu de la forme d'onde sont enregistrés avec la session.

## Vumètres

Pour chaque canal : niveau d'entrée (après le volume d'entrée), niveau de sortie, **voyant CLIP** qui reste allumé, **CRÊTE** maintenue (dBFS), et **PRÉVU** (crête calculée sur la capture avec les réglages actuels). Cliquez sur un canal pour éteindre son voyant, ou sur l'en-tête pour tous les éteindre.

## Paramètres de l'hôte

*Input*, *Output*, *Range Min*, *Range Max*, *Floor = Silence*, *Curve*, *Envelope On*, *Time Base*. Les points des enveloppes ne sont pas des paramètres : ils sont enregistrés dans l'état du plug-in.

## Tests

```bash
cmake --build build --target EnvelopeTest && ./build/EnvelopeTest_artefacts/Release/EnvelopeTest
```

Les tests vérifient les calculs des BPF, le traitement sur 8 canaux, les volumes, le clip, la capture, la sauvegarde de l'état et l'annulation. Ils produisent aussi `editor-global.png` et `editor-canaux.png`.
