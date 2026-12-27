# Multi Envelope

**Version 1.6.0** · VST3 / AU · macOS 11 ou plus récent, Apple Silicon et Intel

Multi Envelope règle et dessine le **volume de tous les canaux** d'un fichier multicanal : une enveloppe globale, une enveloppe par canal, et des volumes fixes. Il fait partie de la **MCD Plugin Suite** (*Multiple Channel Dynamic*) et prend le nombre de canaux de la piste, de 1 à 64 selon l'hôte.

![Dynamique, vue Global](docs/dynamique-global.png)

**Sommaire** : [Installation](#installation) · [Prise en main](#prise-en-main) · [La fenêtre](#la-fenêtre) · [Mode Dynamique](#mode-dynamique) · [Dessiner les enveloppes](#dessiner-les-enveloppes) · [Canaux choisis](#canaux-choisis--modifier-un-groupe-ou-un-seul-canal) · [Écouter la sélection](#écouter-la-sélection) · [Mode Statique](#mode-statique) · [Vumètres](#vumètres-et-écrêtage) · [Selon l'hôte](#selon-lhôte) · [En cas de problème](#en-cas-de-problème) · [Référence](#référence) · [Compilation](#compilation-et-tests) · [Versions](#historique-des-versions)

## Installation

1. Téléchargez `MultiEnvelope-<version>-macOS.zip` dans les **[Releases](https://github.com/rolandcahen/MultiEnvelope/releases/latest)** et décompressez-le.
2. Quittez le DAW, puis copiez, en remplaçant les anciennes versions :
   - `Multi Envelope.vst3` dans `~/Library/Audio/Plug-Ins/VST3/` ;
   - `Multi Envelope.component` dans `~/Library/Audio/Plug-Ins/Components/`.
3. Les plug-ins ne sont pas notarisés par Apple. Si macOS les bloque, tapez dans le Terminal :

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Multi Envelope.vst3" ~/Library/Audio/Plug-Ins/Components/"Multi Envelope.component"
```

4. Relancez le DAW, refaites un scan des plug-ins, puis choisissez **RolandCahen › Multi Envelope**.

`~/Library` est le dossier Bibliothèque de votre compte (dans le Finder : menu *Aller*, touche Option enfoncée). Si une ancienne copie se trouve dans `/Library/Audio/Plug-Ins`, remplacez-la aussi : le DAW pourrait charger la mauvaise.

Les sessions et les fichiers `.menv` des versions précédentes s'ouvrent sans changement.

## Prise en main

1. Sélectionnez un passage dans le DAW et ouvrez Multi Envelope, onglet **Dynamique**.
2. **Lancez la lecture** (ou la préécoute de l'effet) jusqu'au bout de la sélection : la capture est déjà armée. La forme d'onde de chaque canal apparaît.
3. **Dessinez** : un clic ajoute un point, on le glisse pour le placer.
4. **Appliquez** l'effet dans le DAW (*Appliquer*, *Render*), ou laissez le plug-in en insert.

## La fenêtre

| Élément | Rôle |
|---|---|
| **Statique / Dynamique** | Réglages fixes, ou enveloppes dessinées sur la sélection |
| **Global / Canaux** (en Dynamique) | L'enveloppe globale seule, ou la globale et une piste par canal |
| **Annuler / Rétablir** | 40 niveaux, pour les enveloppes (Cmd-Z, Cmd-Maj-Z). Les volumes et les faders n'en font pas partie |
| **Fichier ▾** | Ouvrir ou enregistrer des enveloppes, effacer la capture, journal de diagnostic |
| **Entrée / Sortie** | Volumes généraux, de −48 à +24 dB, dans les deux onglets |

Couleurs : **orange** = global, **vert** = canal, **bleu** = signal traité, **rouge** = écrêtage.

## Mode Dynamique

### Les quatre étapes

1. **Remettre à zéro** : efface toutes les enveloppes du plug-in (annulable). Les automations écrites dans le DAW ne sont pas touchées.
2. **Capturer la sélection** : un plug-in ne voit pas la sélection du DAW. Il faut donc l'écouter une fois, en entier, pour qu'il en relève la durée exacte et la forme d'onde.
3. **Dessiner** les enveloppes sur la forme d'onde.
4. **Appliquer dans le DAW** : le plug-in ne peut pas lancer le rendu lui-même. L'étape s'allume quand tout est prêt.

La capture est armée dès l'ouverture d'une nouvelle instance ; commencer à dessiner annule cet armement. Pour recapturer, cliquez sur l'étape 2, puis relancez la lecture. La capture se termine à l'arrêt de la lecture, quand la préécoute repart au début, ou en cliquant de nouveau sur l'étape 2. Les enveloppes s'appliquent aussi pendant une capture.

Sans capture, tapez la **Durée** à la main, en secondes ou au format `m:ss`.

### Réglages

| Réglage | Effet |
|---|---|
| **Enveloppes actives** | Décoché : les enveloppes n'agissent plus, les volumes fixes restent actifs |
| **Durée** | Durée sur laquelle les enveloppes s'étendent |
| **Temps** | Comment l'enveloppe se cale sur la lecture (voir ci-dessous) |
| **↺ Début** | Repart au début de la sélection, ou à la barre orange en *Origine fixe* |
| **Courbe** | Forme du tracé entre deux points |
| **Plancher = silence** | Coché : un point tout en bas vaut le silence (−∞). Décoché : il vaut le bas de la plage |
| **Plage (dB)** | Limites basse (−120 à −6 dB, −36 par défaut) et haute (0 à +48 dB, +24 par défaut) |

**Temps**

- **Automatique** (défaut) : suit la timeline du DAW si la capture y a situé la sélection. On peut alors lancer la lecture de n'importe où. Transport arrêté, comme pendant un rendu destructif, l'enveloppe part du début du rendu.
- **Début du rendu** : repart de zéro à chaque départ. À choisir pour appliquer les mêmes enveloppes à une autre sélection.
- **Timeline du DAW** : suit la position de la session tant que le transport joue.

**Courbe**

- **Droites** (défaut) : segments droits à l'écran, donc réguliers en dB.
- **Linéaire (amplitude)** : l'amplitude varie régulièrement ; le tracé est courbe à l'écran.
- **Exponentielle** : très progressive du côté faible, rapide du côté fort.
- **Spline (douce)** : courbe lisse qui passe par tous les points sans les dépasser.

Les deux courbes de la version 1.1 restent proposées, sous le nom « Ancienne », dans les sessions qui les utilisent.

### Comment les niveaux se combinent

Les enveloppes sont **relatives** : 0 dB = volume inchangé. Tout s'additionne en dB : volume d'entrée, enveloppe globale, enveloppe du canal, fader du canal, volume de sortie. Par exemple, globale −3 dB et canal +6 dB donnent +3 dB. Un canal dont tous les réglages sont à 0 dB ressort inchangé au bit près.

## Dessiner les enveloppes

![Dynamique, vue Canaux](docs/dynamique-canaux.png)

En vue **Canaux**, la globale est rappelée en pointillés orange sur chaque canal. Avec beaucoup de canaux, la liste défile à la molette. Le signal d'origine est en pâle, le signal traité en bleu, les passages qui écrêteront en rouge.

| Geste | Effet |
|---|---|
| Clic dans le vide | Ajoute un point, qu'on peut aussitôt glisser |
| Glisser un point | Le déplace, sans dépasser ses voisins. Il s'aimante à 0 dB ; Cmd désactive l'aimant |
| Maj + glisser un point | Réglage fin du niveau, sans changer l'instant |
| Cmd + glisser dans le vide | Dessin libre |
| Double-clic ou Suppr sur un point | L'efface. Aux deux extrémités, le double-clic remet à 0 dB |
| Clic droit sur un point | Valeurs de +12 à −24 dB, silence, supprimer |
| Clic droit ailleurs sur une piste | Remettre à 0 dB, copier, coller, copier vers tous les canaux, fondu d'entrée ou de sortie (10 %), inverser, tout remettre à 0 dB |
| Clic dans la règle | Place le curseur de lecture |
| **Option + un de ces gestes sur une piste** | Ne modifie qu'un seul des canaux choisis |

## Canaux choisis : modifier un groupe, ou un seul canal

![Canaux choisis](docs/canaux-choisis.png)

**Tous | Canaux choisis** : la seconde vue n'affiche que les canaux choisis, en grand, pour se concentrer sur eux.

**Choisir** : clic sur le numéro d'un canal, à gauche de sa piste ; **Cmd-clic** pour en ajouter ou en retirer ; **Maj-clic** pour une suite ; ou la liste **Choisir ▾**.

**Tout le groupe** : une modification faite sur un canal choisi s'applique à tous les canaux choisis.

- Quand on déplace un point ou qu'on dessine, chaque canal garde son écart en dB, dans les limites de la plage.
- Les points placés au même instant sont liés et s'allument ensemble au survol. S'il en manque un sur un canal, il est ajouté.
- Amener un point au silence y met tout le groupe. Un canal déjà au silence y reste, sauf si le canal qu'on tient en sort lui aussi.
- Une seule annulation suffit pour tout le groupe.

**Un seul canal** : gardez **Option (Alt)** enfoncée pour ajouter, déplacer, dessiner ou effacer (Option + double-clic, Option + Suppr) sur ce canal seulement. Le choix ne change pas. Pour travailler toujours ainsi, décochez **Choisir ▾ > Modifier ensemble les canaux choisis**.

Un canal qui n'est pas choisi se modifie toujours seul.

## Écouter la sélection

Ces deux modes rejouent la sélection **capturée**, avec les enveloppes en cours. Le DAW lance et arrête toujours la lecture, par exemple à la barre d'espace.

- **Pause / reprise** : la lecture reprend là où elle s'était arrêtée. Un clic dans la règle la déplace aussitôt. Pratique pour parcourir.
- **Origine fixe** : chaque lecture repart de la **barre orange**. Un clic dans la règle déplace la barre. Pratique pour régler un passage en détail.
- Pour réentendre le son du DAW, recliquez sur le bouton allumé.

Ces modes n'agissent que si la fenêtre est ouverte, l'onglet Dynamique affiché et le transport en marche. Un rendu fait transport arrêté ou hors temps réel reçoit toujours le son du DAW ; pour un export en temps réel, éteignez-les ou fermez la fenêtre.

Le son capturé est gardé sur ce Mac, dans `~/Library/Caches/MCD Plugin Suite` (2 Go en tout, effacé après 30 jours sans usage) : on le retrouve en rouvrant le plug-in. **Fichier ▾ > Effacer la capture** l'efface aussi. Une capture de plus de 1 Go ne peut pas être réécoutée.

## Mode Statique

![Statique](docs/statique.png)

Un fader global (le volume de sortie) et un fader par canal, de −60 dB (muet) à +12 dB. Ces volumes restent actifs en mode Dynamique.

| Geste | Effet |
|---|---|
| Glisser un fader | Règle le volume ; Maj pour un réglage fin |
| Double-clic | Revient à 0 dB |
| Clic sur un nom | Choisit ce canal (Cmd : plusieurs, Maj : une suite) |
| Glisser un canal choisi | Règle tout le groupe, chaque canal gardant son écart |
| Option + glisser, Option + double-clic | Règle ce seul fader |
| **Tous les canaux à 0 dB** | Remet tous les faders de canal à 0 dB |

## Vumètres et écrêtage

Pour chaque canal : niveau d'**entrée** (après le volume d'entrée), niveau de **sortie**, voyant **CLIP** qui reste allumé si la sortie dépasse 0 dBFS, **CRÊTE** maintenue, et **PRÉVU** : la crête calculée d'après la capture, avant même le rendu. Un clic sur un canal éteint son voyant ; **Effacer les clips** les éteint tous.

Le plug-in traite le son en 32 bits flottants et ne limite pas : c'est le format du fichier ou de la sortie qui écrête.

## Selon l'hôte

- **Adobe Audition** (éditeur de forme d'onde) : sélectionnez, ouvrez l'effet, lancez la préécoute, dessinez, puis *Appliquer*.
- **Pro Tools** (AudioSuite, via Blue Cat's PatchWork) : *Preview* pour capturer, puis *Render*. Rendez la sélection d'un seul tenant (*Entire Selection*, fichier continu) et non clip par clip, sinon l'enveloppe repart au début de chaque clip.
- **En insert** (Reaper, par exemple) : réglez la piste sur le bon nombre de canaux. En temps *Automatique*, l'enveloppe suit la timeline.

L'éditeur a été mis au point avec Audition. Le traitement est vérifié par des tests automatiques jusqu'à 64 canaux ; Pro Tools avec PatchWork n'a pas encore été essayé avec cette version.

## En cas de problème

| Constat | À vérifier |
|---|---|
| Pas de forme d'onde | Cliquez sur l'étape 2, puis lancez la lecture de la sélection. Une écoute de moins de 0,3 s peut être ignorée |
| L'enveloppe est décalée ou trop courte | La sélection a changé : recapturez-la, ou corrigez la **Durée** |
| La même enveloppe sur une autre sélection | **Temps** sur *Début du rendu* |
| Aucun effet | **Enveloppes actives** doit être coché |
| J'entends toujours la capture | *Pause / reprise* ou *Origine fixe* est allumé : recliquez sur le bouton |
| *Pause / reprise* ne rejoue rien | Le son n'est plus dans le cache (30 jours, autre Mac) : recapturez |
| Une modification touche plusieurs canaux | Ils sont choisis : gardez Option enfoncée, ou décochez *Modifier ensemble* |
| Le DAW charge une ancienne version | Cherchez une copie en double dans `/Library/Audio/Plug-Ins`, puis refaites un scan |

**Fichier ▾ > Journal de diagnostic** écrit dans `~/Documents/Multi Envelope Presets/Multi Envelope diagnostic.txt` ce que l'hôte transmet à chaque bloc (transport, position, boucle, départs détectés, crête). Il reste actif pour toutes les nouvelles instances jusqu'à ce qu'on le décoche.

## Référence

**Paramètres automatisables** : *Input*, *Output*, *Range Min*, *Range Max*, *Floor = Silence*, *Curve*, *Envelope On*, *Time Base*, *Gain 1* à *Gain 64*. Les points des enveloppes ne sont pas des paramètres : ils sont enregistrés avec la session.

**Enregistré avec la session** : réglages, enveloppes, durée, aperçu de la forme d'onde, canaux choisis, mode d'écoute et origine. Le son capturé reste dans le cache de ce Mac.

**Fichiers `.menv`** : toutes les enveloppes et leur durée, dans `~/Documents/Multi Envelope Presets` par défaut.

**Traitement** : 32 bits flottants, sans latence, autant de sorties que d'entrées, 512 points au plus par enveloppe.

## Compilation et tests

Il faut Xcode et CMake 3.22 ou plus récent.

```bash
git clone --recursive https://github.com/rolandcahen/MultiEnvelope.git
cd MultiEnvelope
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
ctest --test-dir build --output-on-failure
```

Les plug-ins sont dans `build/MultiEnvelope_artefacts/Release/VST3` et `…/AU`. Rien n'est installé par défaut : `-DMCD_INSTALL=ON` les copie dans `~/Library/Audio/Plug-Ins`, et `-DMCD_UNIVERSAL=OFF` compile plus vite, pour ce Mac seulement.

- `Source/` : le plug-in. `Tests/` : ses tests, qui produisent aussi les images de cette notice.
- `core/` et `cmake/` : copie du socle commun à la MCD Plugin Suite (capture, position dans la sélection, écoute, affichage).

Les identifiants du plug-in et de ses paramètres sont enregistrés dans les sessions : ne pas les changer.

## Historique des versions

- **1.6** : Option (Alt) pour ne modifier qu'un seul des canaux choisis. Option + clic n'efface donc plus un point : utilisez le double-clic ou Suppr.
- **1.5** : les canaux choisis se modifient ensemble, en courbes et en faders.
- **1.4** : modes *Pause / reprise* et *Origine fixe* ; le son capturé est retrouvé à la réouverture.
- **1.3** : lecture depuis le curseur ; affichage des seuls canaux choisis ; le menu d'une piste passe au clic droit.
- **1.2** : courbes *Droites*, *Linéaire*, *Exponentielle* et *Spline*. **1.2.1** : capture corrigée dans Audition.
- **1.1** : entrée dans la MCD Plugin Suite ; onglets Statique et Dynamique, volume fixe par canal, quatre étapes, 64 canaux au lieu de 16, temps *Automatique*.
- **1.0** : première version.

## Licences

Multi Envelope utilise [JUCE](https://juce.com) 8, distribué sous AGPLv3 ou licence commerciale.
