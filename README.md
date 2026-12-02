# PicoDebugger

**PicoDebugger, ou PicoDbg, associe un IDE C/C++ et un débogueur graphique pour Raspberry Pi Pico, Pico W (RP2040), Pico 2 et Pico 2 W (RP2350 ARM).** Le débogueur propose une **émulation locale partielle** et une **connexion à une vraie carte par SWD**, avec la Raspberry Pi Debug Probe, OpenOCD et GDB.

Le moteur est écrit en **C++11**, indépendant de Qt, et l'interface utilise **Qt Widgets**. Compiler le firmware en ELF32 ARM avant de l'ouvrir. Le mode réel utilise des processus GDB et OpenOCD externes.

**L'émulation reste partielle sur les quatre cartes.** Elle ne reproduit pas tout le silicium et ne garantit pas l'exécution d'un firmware Pico SDK arbitraire. **En mode réel, le firmware s'exécute sur le matériel**, avec ses véritables CPU et périphériques ; les limites portent alors sur les accès de débogage et les vues disponibles. Le catalogue de registres reste incomplet, certains accès sont protégés et les composants externes ne sont pas tous accessibles par SWD. L'intégration matérielle est testée avec des doubles de protocole ; sa validation avec une sonde et une carte physique reste à réaliser.

## Nouveautés de la v0.12.0

- **Horloges et timers en émulation.** ROSC et XOSC alimentent `clk_ref`, qui cadence `WATCHDOG.TICK` sur RP2040 ou les six générateurs `TICKS` sur RP2350. Sur Pico 2 et Pico 2 W, le moteur exécute les handlers d’alarme de `TIMER0` et `TIMER1`, ainsi que SysTick. [Configurer un timer](docs/BOOT_AND_PERIPHERALS.md#activer-un-timer-sur-pico-2)
- **Navigation C/C++.** Suivez un symbole jusqu’à sa définition ou sa déclaration, recherchez ses références ou sites d’appel et basculez entre source et en-tête. Les résultats s’ouvrent directement dans l’éditeur. [Commandes de navigation](docs/IDE.md#naviguer-et-replier-le-code)
- **Édition et validation avant compilation.** Tab et Maj+Tab ajustent la sélection, Ctrl+Maj+I réindente le fichier ou le bloc, et le chevron en marge indique les lignes repliées. Clangd affiche ses diagnostics pendant la frappe et distingue les macros et types du projet dans les thèmes clair et sombre. [Édition et diagnostics](docs/IDE.md#écrire-et-contrôler-le-c-et-le-c)

[Manuel utilisateur](UserManual.md) · [Changelog détaillé de la v0.12.0](docs/RELEASES.md#v0-12-0)

## Commencer

- [Manuel utilisateur](UserManual.md)
- [Installation et lancement](#installation-et-lancement)
- [Programmer en C ou C++ dans l'IDE](#programmer-en-c-ou-c-dans-lide)
- [Synthèse du projet et contexte de reprise](SYNTHESE.md)
- [Déboguer une vraie carte](#déboguer-une-vraie-carte)
- [Guide de connexion et dépannage SWD](docs/HARDWARE_DEBUG.md)
- [Fonctionnalités et limites](#fonctionnalités-et-limites)
- [Cartes prises en charge](#cartes-prises-en-charge)
- [Couverture d’émulation par carte](#couverture-démulation-par-carte)
- [Tutoriel rapide](#tutoriel-rapide)
- [Tutoriel complet : toutes les commandes, fonctions et cas d'usage](docs/TUTORIAL.md)
- [Organisation de l'interface et inspecteurs détachables](docs/INTERFACE.md)
- [Historique des versions](docs/RELEASES.md)
- [Cartes, câblage et compatibilité ELF](docs/BOARDS.md)
- [Piloter le temps virtuel](docs/VIRTUAL_TIME.md)
- [Couverture technique détaillée](docs/COVERAGE.md)

## Installation et lancement

La compilation requiert CMake ≥ 3.16, un compilateur C++11 et les modules Qt Widgets, Xml et Network en version 5.15 ou 6. Python 3 permet de générer les ELF d’exemple et d’exécuter le test d’intégration ELF. La couche graphique Qt6 requiert C++17.

Depuis la racine du dépôt, avec Qt déjà installé :

```sh
cmake -S . -B build-gui -DCMAKE_BUILD_TYPE=Debug -DPICODBG_GUI=ON -DBUILD_TESTING=ON
cmake --build build-gui -j2
ctest --test-dir build-gui --output-on-failure
./build-gui/pico-debugger
```

Le script `bash scripts/build-gui.sh --launch` réalise ces opérations. Sur Debian/Ubuntu, `bash scripts/install-qt-debian.sh --launch` installe aussi Qt5 et les outils nécessaires ; il requiert un accès réseau et `sudo` pour les paquets. Il se lance avec l'utilisateur du bureau, pas dans une session graphique exécutée en administrateur.

CMake accepte `-DPICODBG_QT_MAJOR=AUTO`, `5` ou `6`. `AUTO` préfère Qt6 si disponible, sinon Qt5. Pour imposer Qt6, utiliser un dossier distinct :

```sh
cmake -S . -B build-qt6 -DPICODBG_GUI=ON -DPICODBG_QT_MAJOR=6
cmake --build build-qt6 -j2
```

La v0.12.0 a été testée sous Linux avec **Qt 5.15.15**. Les 21 tests de la configuration Qt et les 13 tests du moteur seul passent. Des essais avec **clangd 19** couvrent la navigation C++, les diagnostics avant compilation et la coloration de symboles issus des en-têtes. Les suites automatisées utilisent des processus simulés pour LSP, SWD et Doxygen. `-DPICODBG_GUI=OFF` permet de compiler le moteur et ses tests sans Qt.

Ouvrir directement un projet ou le débogueur :

```sh
./build-gui/pico-debugger /chemin/projet-cmake
./build-gui/pico-debugger --debugger
./build-gui/pico-debugger --chip rp2040 /chemin/firmware.elf
./build-gui/pico-debugger --board pico2_w /chemin/firmware.elf
./build-gui/pico-debugger --version
```

Le choix de carte est explicite : `--board pico|pico_w|pico2|pico2_w`. L'ancienne option `--chip rp2040|rp2350` sélectionne la carte sans Wi-Fi ; les deux options sont exclusives. La carte n'est pas déduite automatiquement des attributs de l'ELF. L'exécution commence **toujours à l'arrêt**.

## Programmer en C ou C++ dans l'IDE

Sans argument, PicoDebugger ouvre l’IDE et reprend le projet actif lors de sa dernière fermeture. **Fermer le projet** avant de quitter ramène à l’accueil au lancement suivant. Le bouton **Débogueur**, **Ctrl+F5** et **F5** ouvrent le débogueur à la demande. **Fichier → Ouvrir l’IDE** réaffiche la fenêtre de projet. Dans **Projet → Nouveau projet…**, choisir **Bare metal · sans Pico SDK** pour un démarrage C autonome en RAM, ou **Avec Pico SDK** pour utiliser le SDK installé. Les projets bare metal Pico 2 et Pico 2 W reçoivent `include/rp2350_regs.h`. [Guide bare metal et en-tête RP2350](docs/Guide_Pico_2_W_Bare_Metal_RP2350.md#utiliser-len-tête-rp2350-sans-sdk)

Les deux modèles expliquent la compilation et le firmware dans leurs sources. Le modèle autonome commente aussi la toolchain, le script de lien SRAM, les vecteurs, la copie de `.data` et l'effacement de `.bss`. Les démos sans compilateur ARM documentent les instructions Thumb au niveau des opcodes. [Lire les exemples générés](docs/IDE.md#premier-projet)

L’IDE propose la coloration C/C++, le repli des blocs et les diagnostics de clangd pendant la frappe. Le menu **Navigation** ouvre les définitions et déclarations, recherche les sites d’appel et références, et bascule entre la source et son en-tête. Le panneau **Projet → Git…** gère l’index, les diffs, les commits et le dépôt distant avec le Git installé.

La barre **Recherche** se trouve entre l’éditeur et la console. Elle accepte le texte simple et les regex, surligne les occurrences et permet de remplacer ou d’insérer du texte dans tout le projet avec aperçu. Le panneau **TODO** filtre les tâches du projet et ouvre leur ligne de code. [Recherche, opérations globales et TODO](docs/IDE.md#rechercher-et-modifier-du-texte)

Le menu **Documentation** retrouve les balises Doxygen dans les sources et lance la génération avec Doxygen. Les tags de suivi remontent dans le panneau TODO quelle que soit leur casse. **Vues → Thème** bascule entre **Clair** et **Sombre** dans l'IDE et le débogueur. [Documenter le code avec Doxygen](docs/IDE.md#documenter-le-code-avec-doxygen)

**Ctrl+B** compile. Dans l'IDE, **F5** ou **Ctrl+F5** charge l'ELF à l'arrêt en émulation. **Téléverser et déboguer sur la carte…** propose la Flash ou la RAM puis laisse la carte arrêtée. **F10** avance d'une instruction depuis les deux fenêtres. Dans le débogueur, **F5** continue l'exécution. **Maj+F5** met en pause depuis les deux fenêtres.

À l'arrêt, l'IDE affiche côte à côte le C et l'assembleur d'un ELF compilé avec `-g`. Une flèche turquoise désigne la ligne C du PC et ses instructions sont surlignées. Placer le curseur sur une autre ligne C affiche ses instructions en violet. Le code reprend toute la largeur de l'éditeur pendant l'exécution continue. Le menu **Vues** du débogueur permet de masquer son propre assembleur pour dégager la place pour les périphériques. [Correspondance C et assembleur](docs/IDE.md#suivre-le-c-et-lassembleur)

**Compilation → Outils du projet…** affiche les outils détectés. **Installer les dépendances localement…** télécharge les outils sélectionnés dans l'espace utilisateur de PicoDebugger. L'installateur lit les versions, les URL et les contrôles d'intégrité dans le catalogue. [Catalogue des dépendances](config/dependencies.json) · [Installation et mises à jour](docs/IDE.md#installer-les-dépendances-dans-lespace-de-picodebugger)

## Déboguer une vraie carte

La **Raspberry Pi Debug Probe** fournit la connexion **SWD** utilisée par les Pico. Le port USB habituel de la carte permet notamment le chargement BOOTSEL/UF2 ; il ne remplace pas cette sonde pour le pas à pas, l'arrêt des CPU et les points d'arrêt. Relier **SWDIO, SWCLK et GND** entre la sonde et la carte, puis alimenter la carte séparément, par exemple par son USB. Voir le [guide officiel de la Debug Probe](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html).

Installer un GDB capable de déboguer ARM (`gdb-multiarch` ou `arm-none-eabi-gdb`) et un OpenOCD compatible avec la puce. OpenOCD doit fournir `interface/cmsis-dap.cfg` et `target/rp2040.cfg` ou `target/rp2350.cfg`, avec les pilotes correspondants ; pour le RP2350, utiliser une version compatible du [dépôt Raspberry Pi OpenOCD](https://github.com/raspberrypi/openocd). Les chemins des exécutables et des scripts sont configurables dans l'application.

1. Choisir **Pico**, **Pico W**, **Pico 2** ou **Pico 2 W** dans la barre d'outils. Ouvrir son ELF en émulation si l'on souhaite d'abord l'essayer dans le modèle.
2. Choisir **Cible → Carte réelle · SWD**, puis **Connecter la sonde…**. Laisser le lancement automatique d'OpenOCD pour la sonde officielle, ou indiquer un serveur GDB externe. La connexion arrête la cible et vérifie la famille RP2040/RP2350. La variante W reste un choix utilisateur.
3. Ouvrir l'ELF avec **Ctrl+O**. En mode réel, cela charge **les symboles seulement** ; un ELF déjà ouvert en émulation est repris automatiquement comme fichier de symboles à la connexion.
4. Choisir **Cible → Téléverser l'ELF sur la carte…** : **Flash** pour un firmware amorçable destiné à cette carte, ou **RAM** pour un ELF entièrement en SRAM, avec table de vecteurs SP/PC. Le dialogue indique le fichier et l'écriture de mémoire à effectuer. Après transfert, la cible reste arrêtée.
5. Utiliser **F5** pour lancer, **F10** pour avancer d'une instruction sur le cœur sélectionné, **Maj+F5** pour mettre en pause et **Ctrl+R** pour réinitialiser la carte et l'arrêter. Les breakpoints, watchpoints et expressions restent accessibles dans les vues habituelles. **Cible → Relire l'état matériel** renouvelle les lectures à l'arrêt. La barre d'état affiche le mode, la carte sélectionnée et l'état de connexion. Survoler son texte pour voir la famille de puce vérifiée et le diagnostic complet.
6. **Cible → Émulation** déconnecte la sonde puis recharge l'ELF dans le modèle. Les points d'arrêt propres à la session doivent être recréés lors du changement de mode.

| Fonction en mode réel | Pico | Pico W | Pico 2 | Pico 2 W | Limite / commentaire |
|---|---|---|---|---|---|
| Connexion Debug Probe / SWD | RP2040 | RP2040 | RP2350 ARM | RP2350 ARM | Configurations OpenOCD prévues pour les quatre profils ; validation physique encore à faire. Famille vérifiée, variante W non détectée. |
| Téléversement ELF Flash ou RAM | Implémenté | Implémenté | Implémenté | Implémenté | ELF ARM adapté à la carte ; boot Flash valide ou vecteurs RAM. UF2/BIN et RISC-V ne sont pas chargés. |
| Exécution, pause, reset, pas instruction | Implémenté | Implémenté | Implémenté | Implémenté | CPU réels via GDB et OpenOCD. La console propose également un pas source avec les informations DWARF. |
| Breakpoints / watchpoints | Matériels | Matériels | Matériels | Matériels | Nombre limité par la puce et le serveur. Watchpoints alignés de 1, 2 ou 4 octets. En écriture, GDB arrête l'exécution lorsque la valeur surveillée change. |
| CPU, mémoire, pile, assembleur, expressions | Lectures réelles | Lectures réelles | Lectures réelles | Lectures réelles | Valeurs masquées pendant l’exécution. Registres standard éditables à l’arrêt, registres supplémentaires accessibles dans le menu du tableau, piles déroulées par GDB. |
| Périphériques du SoC | Matériel réel | Matériel réel | Matériel réel | Matériel réel | Leur fonctionnement ne dépend plus du simulateur. Inspection limitée aux registres décrits/accessibles ; certaines lectures nécessitent « Lire une fois ». |
| CYW43 / Wi-Fi / Bluetooth | Sans objet | Matériel réel | Sans objet | Matériel réel | Pilotés par le firmware des cartes W ; pas d'inspection directe du composant radio par cette connexion SWD. |
| Liaison UART de la Debug Probe | TX/RX | TX/RX | TX/RX | TX/RX | Onglet **Outils → Série TX/RX**, utilisable en parallèle du SWD. |
| Temps virtuel / injection UART simulée | Sans objet | Sans objet | Sans objet | Sans objet | Fonctions réservées à l'émulation. |

**Cible → Moniteur série de la sonde…** (**Ctrl+Maj+U**) ouvre l’onglet **Série TX/RX**. Relier les masses, le TX de la carte au RX de la sonde et le TX de la sonde au RX de la carte pour envoyer du texte. Choisir le port et le débit du firmware (115200 par défaut), puis **Connecter**. Le journal défile pendant l'exécution, peut rester sur une ligne pour la relire et s'enregistre en texte. [Câblage et configuration UART](docs/HARDWARE_DEBUG.md#lire-les-traces-uart)

Les périphériques, le DMA et le watchdog peuvent continuer à évoluer pendant l'arrêt des CPU. Les accès dépendent de la puce, de ses protections et du serveur OpenOCD. Pour les registres à effets de lecture, utiliser **Lire une fois · effets possibles** dans l'inspecteur ou **Lire registre 32 bits une fois** dans la vue Mémoire. Une lecture peut consommer une donnée de FIFO, acquérir un spinlock ou effacer un indicateur. [Guide matériel et dépannage](docs/HARDWARE_DEBUG.md)

## Fonctionnalités et limites

Le tableau suivant décrit le **mode émulation**. Les différences du mode réel figurent ci-dessus.

| Fonction | Ce que fournit l'application |
|---|---|
| Chargement | ELF32 ARM little-endian, lié (`ET_EXEC`), avec segments `PT_LOAD` et symboles lorsqu'ils sont présents. Pas de chargement UF2/BIN ni d'édition de liens. |
| Démarrage | Chargement direct de l'image, SP/PC issus des vecteurs reconnus ; sinon `e_entry` et sommet de SRAM, avec diagnostic explicite. Boot ROM et lancement ROM du cœur 1 absents. |
| Exécution | Pas instruction du cœur sélectionné, exécution alternée des cœurs démarrés, pause, reset/restart et démarrage manuel d'un cœur. Temps virtuel reproductible, sans précision cycle par cycle. |
| Temps virtuel | Horloge depuis reset, avance choisie en µs/ms avec firmware ou CPU figés, pause interruptible depuis la GUI. |
| Cartes | Quatre profils, câblage décrit et voyant de LED intégrée dans la barre d’état. Sur les profils W, l’état du CYW43 est indisponible. |
| CPU | Registres des deux cœurs côte à côte, SP/LR/PC, xPSR, MSP/PSP, CONTROL, PRIMASK, flags NZCV/T/IPSR et états retenu/sommeil/lockup. |
| Assembleur | Désassemblage Thumb, opcodes, adresses, symbole ELF proche, suivi de PC et navigation par expression. PC désigne la prochaine instruction à exécuter. |
| Mémoire et pile | Vue hexadécimale/ASCII, cartographie des régions et piles par cœur avec le nom de fonction, les mots SRAM et les appels observés. |
| Arrêts | Breakpoints d'adresse avant instruction ; watchpoints de plage mémoire après accès CPU, en lecture, écriture ou les deux ; arrêt sur `BKPT`. |
| Expressions | Calculs entiers 32 bits, registres, adresses de symboles, lectures `read8/16/32` et déréférencement. Expressions surveillées par cœur et console `print`. Pas de variables typées, d'affectation ou d'appel de fonction cible. |
| Périphériques | Catalogue, recherche, adresses nommées, accès, valeurs disponibles, bits et significations symboliques. Inspection sans dépiler les FIFO, acquitter les IRQ ou acquérir les spinlocks. |
| Interface | Cœurs et piles côte à côte, mémoire et périphériques modulables, console repliable, inspecteurs détachables et fenêtre indépendante (`Ctrl+Maj+I`) : catalogue général ou périphérique précis, registres et bits simultanés. |
| UART | Capture des octets TX et injection de texte UTF-8 dans RX, pour les deux UART modélisés. |
| Exemples | ELF d'exemple générables sans compilateur ARM et tests d'intégration utilisant directement le moteur. |
| Source C | Correspondance ligne C ↔ adresses via DWARF, aperçu et surlignage partagé avec l'IDE. F10 avance d'une instruction. |

Les écritures depuis le débogueur se font sur cible arrêtée, par les commandes d'édition de la mémoire, des registres ou de leurs champs. Le rafraîchissement présente un instantané entre les tranches d'exécution.

### Cartes prises en charge

Les quatre cibles sont sélectionnables dans le GUI ou avec `--board`. **Toutes restent des simulations partielles**, y compris les modèles RP2040. Les capacités ci-dessous sont celles des profils du simulateur.

| Carte | Valeur de `--board` | CPU ciblé par le modèle | SRAM / Flash | LED intégrée et limite du modèle |
|---|---|---|---|---|
| Raspberry Pi Pico | `pico` | RP2040 / Cortex-M0+ | 264 Kio / 2 Mio | Le voyant suit la sortie GPIO25. |
| Raspberry Pi Pico W | `pico_w` | RP2040 / Cortex-M0+ | 264 Kio / 2 Mio | CYW43, WL_GPIO0 : LED non émulée. GPIO25 sert à la sélection radio. |
| Raspberry Pi Pico 2 | `pico2` | RP2350 / Cortex-M33 | 520 Kio / 4 Mio | Le voyant suit la sortie GPIO25. |
| Raspberry Pi Pico 2 W | `pico2_w` | RP2350 / Cortex-M33 | 520 Kio / 4 Mio | CYW43, WL_GPIO0 : LED non émulée. GPIO25 sert à la sélection radio. |

Pico W utilise le même modèle RP2040 que Pico ; Pico 2 W utilise le même modèle RP2350 que Pico 2. Leurs informations de câblage diffèrent, mais ces profils W n'ajoutent aucune émulation du CYW43, du Wi-Fi ou du Bluetooth. Le RP2350 est pris en charge uniquement en ARM/Thumb ; son mode RISC-V/Hazard3 n'est pas émulé.

### Couverture d'émulation par carte

Les statuts portent sur **la fonction précise de chaque ligne**, et non sur la conformité de toute la carte :

- **Supportée** : émulation disponible dans le modèle logiciel, dans le périmètre indiqué.
- **Partielle** : un sous-ensemble fonctionne ; des modes ou comportements matériels manquent.
- **Aucune — pas d'émulation** : fonction non émulée, même si ses registres sont décrits dans le catalogue.
- **Sans objet** : composant ou architecture absent de la carte concernée.

« Supportée » ne signifie pas reproduction cycle par cycle ni validation sur silicium. Le chargement d'un ELF compatible ne garantit pas que toutes ses instructions et tous ses accès périphériques pourront s'exécuter.

#### CPU, mémoire et démarrage

| Fonction | Pico | Pico W | Pico 2 | Pico 2 W | Commentaire / détails |
|---|---|---|---|---|---|
| Instructions CPU ARM/Thumb | Partielle | Partielle | Partielle | Partielle | Thumb court usuel, BL, MRS/MSR partiels et barrières. RP2350 : ajout de MOVW/MOVT et CBZ/CBNZ au moteur commun ; pas de moteur Cortex-M33 complet. |
| Deux contextes CPU, registres et piles | Supportée | Supportée | Supportée | Supportée | État propre à chaque cœur, SRAM commune ; les limites du jeu d'instructions restent celles de la ligne précédente. |
| Exécution multicœur | Partielle | Partielle | Partielle | Partielle | Alternance déterministe des cœurs démarrés ; cœur 1 initialement retenu, lancement manuel. Pas d'arbitrage de bus, de contention ni de démarrage ROM multicœur. |
| SRAM : lecture, écriture, exécution | Supportée | Supportée | Supportée | Supportée | 264 Kio sur RP2040 avec alias non entrelacés ; 520 Kio sur RP2350 en vue linéaire. Aucun timing d'accès matériel. |
| Flash : lecture et exécution de l'image chargée | Supportée | Supportée | Supportée | Supportée | 2 Mio sur Pico/Pico W, 4 Mio sur Pico 2/Pico 2 W ; octets fournis par l'ELF. |
| Programmation Flash, cache et contrôleur XIP | Aucune | Aucune | Aucune | Aucune | La lecture de l'image Flash ne simule ni son contrôleur, ni l'effacement, ni la programmation. |
| Entrée et retour d'exception CPU | Partielle | Partielle | Partielle | Partielle | Cadres MSP/PSP pour HardFault, SVC et IRQ couvertes sur RP2040, et pour les IRQ TIMER0/1 et SysTick sur RP2350. |
| Extensions Cortex-M33 : Thumb-2 général, IT, division, DSP, FPU, accès exclusifs, MPU, TrustZone | Sans objet | Sans objet | Aucune | Aucune | Hors couverture RP2350. Les extensions limitées citées plus haut ne constituent pas une prise en charge générale d'ARMv8-M. |
| CPU RISC-V / Hazard3 | Sans objet | Sans objet | Aucune | Aucune | Seul le mode ARM/Thumb du RP2350 est ciblé. |
| Boot ROM, boot2 et boot matériel complet | Aucune | Aucune | Aucune | Aucune | Démarrage direct depuis les vecteurs ELF ou `e_entry`, toujours à l'arrêt ; pas de démarrage sécurisé RP2350 ni de compatibilité générale Pico SDK. |
| Horloge de session et avance du temps virtuel | Supportée | Supportée | Supportée | Supportée | Avance en µs/ms avec firmware ou CPU figés, pause et reset. Un quantum représente 1 µs virtuelle ; aucune précision au cycle CPU réel. |

Le détail des instructions, fautes, exceptions, alias mémoire et hypothèses temporelles figure dans [COVERAGE.md](docs/COVERAGE.md).

#### Périphériques et composants de carte

| Fonction | Pico | Pico W | Pico 2 | Pico 2 W | Commentaire / détails |
|---|---|---|---|---|---|
| TIMER | Partielle | Partielle | Partielle | Partielle | RP2040 : un TIMER ; RP2350 : TIMER0/1 indépendants, LOCKED/SOURCE. Compteurs 64 bits, quatre alarmes par timer et IRQ ; sources d'horloge virtuelles, sans arbre d'horloge matériel. |
| ROSC / XOSC / CLOCKS | Partielle | Partielle | Partielle | Partielle | Oscillateurs virtuels, stabilisation XOSC, sélection et diviseur de `clk_ref` reliés aux générateurs de ticks. |
| TICKS | Sans objet | Sans objet | Partielle | Partielle | Six diviseurs indépendants avec registres CTRL/CYCLES/COUNT. Sorties reliées à TIMER0/1 et SysTick. |
| UART0/1 | Partielle | Partielle | Partielle | Partielle | FIFO TX/RX, capture TX, injection RX, loopback interne, seuils/IRQ et timeout virtuel. Pas de baud physique, modem, IrDA, DMA ni simulation complète des erreurs de trame. |
| SPI0/1 | Partielle | Partielle | Partielle | Partielle | Maître Motorola 4–16 bits, FIFO et IRQ, uniquement en loopback interne. Pas d'esclave externe, de mode esclave ni de DMA. |
| PWM | Partielle | Partielle | Partielle | Partielle | 8 slices sur RP2040, 12 sur RP2350 ; compteurs, diviseur, CC/TOP bufferisés, wrap et IRQ. Pas de forme d'onde sur broche, d'entrée B ni de DREQ/DMA. |
| SIO : CPUID, FIFO inter-cœurs, spinlocks, GPIO | Partielle | Partielle | Partielle | Partielle | Identifiant de cœur, échanges FIFO, verrous et registres GPIO OUT/OE avec SET/CLR/XOR ; registres bas/hauts aux adresses RP2350. Pas de pinmux, d'entrées électriques, d'interpolateurs ni de doorbells RP2350. |
| Commande de la LED intégrée | GPIO25/SIO | Aucune | GPIO25/SIO | Aucune | Le voyant suit la configuration du pad et la sortie SIO. Sur W, il affiche un état indisponible pour WL_GPIO0. |
| RESETS | Partielle | Partielle | Partielle | Partielle | Lignes actives au démarrage. Libération immédiate des blocs sélectionnés. Maintien en reset des modèles TIMER/UART/SPI/PWM et des banques GPIO. |
| WATCHDOG | Partielle | Partielle | Partielle | Partielle | Registres SCRATCH0..7, plus `TICK` sur RP2040. Expiration et reset watchdog hors couverture. |
| NVIC / SysTick / SCB | Partielle | Partielle | Partielle | Partielle | Enable/pending, compteur virtuel et VTOR par cœur. Le RP2350 expose deux banques pour IRQ0..51 et exécute les handlers TIMER0/1 et SysTick avec des priorités fixes. |
| ADC / I2C0/1 / DMA / PIO | Aucune | Aucune | Aucune | Aucune | Registres et champs décrits, sans conversions ADC, transferts I2C/DMA ni exécution PIO. PIO0/1 sur RP2040 ; PIO0/1/2 sur RP2350. Valeurs courantes indisponibles. |
| USB, horloges / PLL, gestion de l'alimentation | Aucune | Aucune | Aucune | Aucune | Blocs inventoriés, descriptions incomplètes ou absentes. Pas de trafic USB, de fréquences physiques ni de simulation de l'alimentation. |
| GPIO du banc 0 | Partiel | Partiel | Partiel | Partiel | Configuration des pads, contrôle numérique SIO et interruptions. Les connexions électriques externes restent documentaires. |
| CYW43, Wi-Fi et Bluetooth | Sans objet | Aucune | Sans objet | Aucune | Composant radio externe des cartes W ; câblage documenté, sans modèle de puce ni de réseau. |
| Autres blocs propres au RP2350 : HSTX, OTP, TRNG, SHA256 | Sans objet | Sans objet | Aucune | Aucune | Présence dans la cartographie uniquement ; aucun comportement émulé. |

**Une description de registre n'est pas une émulation.** Le catalogue peut afficher le nom, l'adresse et les champs d'un bloc sans fournir de valeur courante ni permettre au firmware de l'utiliser. Les autres blocs inventoriés, notamment RTC sur RP2040 et CoreSight, restent sans modèle d'exécution. Un accès ou un mode hors couverture peut arrêter l'exécution avec un diagnostic « non émulé ».

Le catalogue fourni décrit notamment les GPIO des deux puces. **Vues → Périphériques → Télécharger le catalogue SVD de la puce** charge les descriptions du SDK officiel. Le débogueur détecte aussi le SVD du Pico SDK configuré et peut importer un fichier SVD local. Les registres ajoutés par ce catalogue restent documentaires en émulation.

Voir [Démarrage ELF, périphériques et Qt](docs/BOOT_AND_PERIPHERALS.md) pour les limites de chaque modèle.

## Tutoriel rapide

1. Lancer `./build-gui/pico-debugger --demo`, conserver **Pico / RP2040** et **Contexte : cœur 0**. L'exemple est déjà à l'arrêt.
2. Appuyer trois fois sur **F10** : R0 vaut `1`, PC vaut `0x10000206`. Le prochain `STR` n'a pas encore écrit le compteur. Un quatrième pas écrit `1` à `0x20000000`.
3. Faire **Ctrl+R**, puis **F9**, saisir `0x10000206` et **F5** : arrêt avant cette écriture. **F10** exécute l'instruction. Supprimer ce breakpoint dans **Points d'arrêt / watchpoints**.
4. Faire **Ctrl+R**, utiliser **Débogage → Ajouter un watchpoint mémoire**, saisir `counter`, taille `4`, accès **Écriture**, puis **F5** : arrêt après la première écriture. Dans **Console** (`Ctrl+5`), `print read32(counter)` affiche `1` sans déclencher le watchpoint.
5. Ajouter `read32(counter)` avec **Ctrl+E** pour suivre sa valeur. La colonne Surveillance apparaît. Supprimer le watchpoint dans son onglet **Arrêts** pour poursuivre librement jusqu'au `BKPT` de l'exemple.
6. Faire **Ctrl+P**, puis double-cliquer **TIMER** : son inspecteur s'ouvre en onglet. Sélectionner un registre, utiliser **Bits** et les filtres. **Détacher** ouvre une fenêtre indépendante ; **Rassembler** la ramène dans l'application. La pause fige le temps virtuel.
7. Pour conserver le code visible, ouvrir **Vues → Fenêtre des périphériques** (`Ctrl+Maj+I`) ; choisir **Vue générale** ou un bloc précis. Les registres et leurs bits restent visibles ensemble.
8. Faire **Ctrl+6**, choisir une durée et **Exécuter le firmware** ou **CPU figés · périphériques seuls**, puis **Avancer**. Le second mode fait progresser les périphériques et SysTick sans exécuter une instruction ; **Pause** annule la durée restante.

Pour une démonstration Pico 2 avec UART/PWM/GPIO/timer :

```sh
python3 examples/make_peripheral_demo.py build-gui/rp2350-peripherals.elf --chip rp2350
./build-gui/pico-debugger --chip rp2350 build-gui/rp2350-peripherals.elf
```

Ouvrir **UART0**, choisir son onglet **UART · TX / RX**, puis **F5** : la sortie TX affiche `OK` et le programme atteint `BKPT #3`. Injecter `RX`, revenir à **Registres**, sélectionner `UARTDR` : la première valeur RX inspectée est `0x52`. L'inspection ne consomme pas cet octet. Ces ELF sont des exemples de démarrage direct pour le débogueur ; ils ne sont pas livrés comme images UF2 amorçables sur carte.

Le [tutoriel complet](docs/TUTORIAL.md) développe ce parcours, le multicœur, les autres vues, tous les menus/raccourcis, les expressions, les erreurs et les cas d'usage.

Un [exemple C de démarrage puis clignotement de la LED](tests/firmware/boot_blink/README.md) est disponible dans `tests/firmware/boot_blink`, avec CMake et Makefile autonomes. Il propose un ELF de startup C pour PicoDbg et une configuration Pico SDK produisant une UF2 pour Pico/Pico 2 sans Wi-Fi ; les différences entre ces deux démarrages sont documentées.

## Validation et maintenance

Le projet propose **18 suites CTest sur Linux/Qt5 avec Python 3**, dont `probe_protocol_and_gui` pour GDB/MI, le chargement Flash/RAM, les erreurs, le cycle de vie OpenOCD et le passage entre les modes dans la GUI. Cette suite utilise des processus de test, sans sonde ni carte. Les 17 suites existantes couvrent le moteur, le chargement ELF, les périphériques, les quatre cartes, le temps virtuel et les interactions GUI (dont les fenêtres indépendantes et le focus des listes). Les 13 suites sans Qt passent également. Les tests graphiques utilisent `offscreen`. Les vérifications de périphériques ont également été exécutées sous ASan/UBSan ; Qt6, le compositeur Wayland natif et la comparaison au silicium ne sont pas validés par ces tests.

```sh
cmake -S . -B build-sanitize -DPICODBG_GUI=OFF -DPICODBG_SANITIZERS=ON
cmake --build build-sanitize -j2
ctest --test-dir build-sanitize --output-on-failure
```

Si l'environnement empêche LeakSanitizer de fonctionner, utiliser `ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build-sanitize --output-on-failure` : ASan/UBSan restent actifs, mais les fuites ne sont pas vérifiées.

| Emplacement | Responsabilité |
|---|---|
| `include/picodbg/`, `src/core/` | API C++11, CPU, décodeur Thumb, ELF, mémoire, ordonnanceur et modèles de périphériques. |
| `src/core/registers/` | Descriptions matérielles par famille, indépendantes du comportement des modèles. |
| `src/qt/` | Fenêtre principale, inspecteurs, backend matériel GDB/MI, gestion OpenOCD et compatibilité Qt. |
| `tests/`, `examples/`, `scripts/` | Vérifications, ELF reproductibles, compilation et collecte des références. |

Documents de référence : [tutoriel](docs/TUTORIAL.md), [architecture](docs/ARCHITECTURE.md), [couverture](docs/COVERAGE.md), [versions et deltas](docs/RELEASES.md), [sources officielles](docs/REFERENCES.md). Les descriptions reposent notamment sur le Pico SDK figé à **2.2.0**. `python3 scripts/fetch-reference-docs.py --list` liste les références sans réseau ; sans `--list`, le script les télécharge sur une machine disposant d'un accès réseau.
