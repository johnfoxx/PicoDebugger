# Couverture effective — après v0.4.0

Pour le **mode réel SWD**, voir [connexion et usage de la Debug Probe](HARDWARE_DEBUG.md). Les descriptions de simulation, temps virtuel et accès sans effet de bord de ce document concernent le **mode émulation**.

L'objectif initial est un débogueur complet, fiable sur le matériel réel. **Cette première implémentation ne satisfait pas encore cet objectif de fidélité complète.** La présence d'un périphérique dans la cartographie n'implique pas son émulation.

Le profil Pico 2 réutilise le moteur Thumb du RP2040 avec quelques extensions (MOVW/MOVT, CBZ/CBNZ). Sur Cortex-M33, les handlers d’alarmes TIMER0/1 et SysTick s’exécutent avec un cadre d’exception de base. Les deux profils portent le libellé « partiel ». Le dialogue **Aide → Couverture et limites** explicite les différences.

| Élément | RP2040 | RP2350 ARM |
|---|---|---|
| Deux contextes CPU/registres/piles | Oui | Oui, CPU partiel |
| SRAM partagée | 264 Kio + alias non entrelacés | 520 Kio, vue linéaire |
| Flash XIP | Lecture, 2 Mio | Lecture, 4 Mio |
| Boot ROM / boot2 / ROM multicœur | Non | Non |
| Thumb 16 bits usuels | Implémentés, validation partielle | Idem, sans IT |
| Instructions 32 bits | BL, MRS/MSR partiels, barrières | Idem + MOVW/MOVT |
| ARMv8-M, sécurité, TrustZone, MPU | Non modélisé | Non |
| FPU, DSP, accès exclusifs, division | Non | Non |
| HardFault, SVC, cadre d'exception | Modèle de base MSP/PSP | Cadre MSP/PSP pour TIMER0/1 et SysTick ; HardFault/SVC hors couverture |
| NVIC | Enable/pending, priorités fixes | Deux banques pour IRQ0..51 ; exécution des IRQ0..7, priorités fixes |
| SysTick | Horloge CPU virtuelle ou WATCHDOG.TICK | Horloge CPU ou générateur TICKS PROCx ; exception émulée |
| SIO CPUID/FIFO/spinlocks | Oui ; IRQ FIFO modélisées | Oui ; IRQ FIFO en attente, pas d'entrée M33 |
| SIO GPIO OUT/OE et SET/CLR/XOR | Latches de sortie uniquement | Latches bas/hauts aux adresses RP2350 |
| GPIO du banc 0 | Contrôle, pads, niveaux SIO et IRQ | Idem, avec isolation des pads |
| Timer | Compteur 64 bits, quatre alarmes/IRQ ; temps virtuel | TIMER0/1 indépendants, LOCKED/SOURCE, alarmes/IRQ ; temps virtuel |
| TICKS | Sans objet | Six générateurs avec CTRL/CYCLES/COUNT ; sorties TIMER0/1 et SysTick |
| ROSC / XOSC / CLOCKS | Oscillateurs virtuels, délai XOSC, sélection et division de `clk_ref` | Idem, registres propres au RP2350 |
| UART0/1 | FIFO, loopback, TX/RX, IRQ et timeout virtuel | Idem, IRQ33/34 |
| SPI0/1 | Maître loopback, FIFO et IRQ | Idem, IRQ31/32 |
| PWM | 8 slices, compteurs/diviseur/wrap/IRQ | 12 slices, deux lignes IRQ |
| RESETS | Reset des modèles présents, complétion immédiate | Idem, bits propres au RP2350 |
| WATCHDOG | SCRATCH0..7 et TICK | SCRATCH0..7 uniquement |
| I2C/PLL/PIO/DMA/USB/ADC | Non | Non |
| Cache, contrôleur XIP, programmation Flash | Non | Non |
| RISC-V Hazard3 | Sans objet | Non |
| UF2/BIN/DWARF/démanglage C++ | Non ; ELF32 ARM + symboles | Idem |

## Instructions et exceptions

Le décodeur couvre les encodages Thumb courts de LSL/LSR/ASR/ROR, ADD/SUB/ADC/SBC/RSB, MOV/CMP/CMN, AND/EOR/ORR/BIC/MVN/TST/MUL, BX/BLX, LDR/STR mot/demi-mot/octet avec variantes signées en offset registre, ADR, arithmétique SP, PUSH/POP/LDM/STM, SXTB/SXTH/UXTB/UXTH, REV/REV16/REVSH, branchements conditionnels et inconditionnels, SVC/BKPT/UDF, CPSIE/CPSID, NOP/YIELD/WFI/WFE/SEV. CBZ/CBNZ sont activés seulement pour RP2350.

MRS/MSR couvrent les vues APSR/IPSR/xPSR, MSP/PSP, PRIMASK et CONTROL.SPSEL. Le mode non privilégié est refusé. Les barrières utilisent un modèle séquentiel sans écritures différées. Les encodages réservés/imprévisibles ne constituent pas une couverture validée, même dans une famille reconnue. IT, Thumb-2 général, FPU, DSP et TrustZone ne sont pas implémentés.

Une instruction UDF, un accès non aligné sur RP2040, un branchement non-Thumb ou une adresse hors cartographie provoquent une tentative d'entrée HardFault sur RP2040. Le cadre R0–R3/R12/LR/PC/xPSR, MSP/PSP, l'alignement et les retours `0xfffffff1`, `0xfffffff9`, `0xfffffffd` sont modélisés. Un HardFault dans HardFault provoque un lockup.

`NON ÉMULÉ` est distinct de `FAUTE CPU`. Il indique une instruction ou un périphérique hors couverture, avec arrêt jusqu'au reset. Une instruction interrompue peut avoir des effets partiels, notamment les transferts multiples ; l'état n'est pas une transaction annulée ni un état architectural certifié.

Les priorités configurables, NMI, PendSV, tail-chaining, late arrival et tous les détails des fautes d'empilement restent à implémenter. Les registres CFSR/HFSR/BFAR du Cortex-M33 ne sont pas simulés ; le diagnostic logiciel `lastFault` n'est pas présenté comme un registre matériel.

## Temps, multicœur et observation

`run` alterne les cœurs démarrés, un pas à la fois. Chaque pas représente une microseconde virtuelle et les générateurs de ticks suivent leurs sources et diviseurs. Une alarme alimentée peut faire avancer le temps pendant l’attente `WFI`/`WFE`. L’inspection et la pause hôte figent le temps virtuel.

Le cœur 1 commence retenu et doit être lancé explicitement avec une entrée et un SP. Le protocole ROM/FIFO de lancement n'est pas remplacé par une heuristique. Les deux cœurs partagent la SRAM ; leurs registres système sont distincts.

La GUI lit l'état entre deux tranches synchrones. Les lectures d'inspection ne déclenchent pas de watchpoint, ne dépilent pas de FIFO, n'acquièrent pas de spinlock et n'effacent pas COUNTFLAG. La vue hexadécimale en octets ne lit pas les MMIO : utiliser l'inspecteur périphérique ou `read32(adresse)` pour les registres modélisés. Les accès impossibles s'affichent `??`/« indisponible ».

Les watchpoints s'arrêtent **après** l'instruction, y compris sur les plages qui se chevauchent et les empilements d'exception. Ils ne déclenchent pas sur le fetch des instructions. Les breakpoints s'arrêtent avant instruction. BKPT est un arrêt du débogueur, PC avancé à l'instruction suivante.

Dans l’inspecteur de pile, **Hex / bin** affiche les bits de la valeur quand ils sont disponibles. Un clic alterne entre hexadécimal et binaire sans zéros de tête. Le double-clic édite une valeur modifiable dans ce format. La colonne **Décodé** conserve la représentation du type.

## Timers et inspection des périphériques

Le module `Timer` couvre les registres de `0x40054000` à `0x40054040` : écriture du temps en deux parties, capture de la partie haute lors de la lecture CPU de TIMELR, lectures brutes, alarmes auto-désarmées, ARMED/INTR W1C, INTE/INTF/INTS et PAUSE. La capture haute est partagée entre les cœurs, comme le périphérique. L'inspection ne modifie pas cette capture. Les alias XOR/SET/CLR des registres RW sont pris en charge.

Les quatre lignes IRQ alimentent les deux contextes NVIC. Un niveau maintenu ne recrée pas une interruption en attente pendant son propre handler ; il est réévalué au retour. Le modèle d'IRQ conserve les limites du NVIC actuel : priorités fixes, pas de préemption externe imbriquée ni de synchronisation cycle par cycle.

Le démarrage ELF direct préconfigure `WATCHDOG.TICK` sur RP2040 et laisse TICKS désactivé sur RP2350. Les deux blocs reçoivent `clk_ref`, qui suit la source ROSC ou XOSC et les diviseurs programmés. Le quartz virtuel fonctionne à 12 MHz, comme ROSC avec son diviseur initial. Les réglages analogiques de ROSC sont mémorisés pour l’inspection. `clk_sys` fournit un cycle virtuel par quantum pour `SOURCE = 1`. Un `CYCLES` nul ne produit aucun tick dans le modèle. Les générateurs WATCHDOG et RISCV du RP2350 exposent leur décompte, leurs consommateurs restant hors couverture.

La pause hôte fige le temps virtuel. L’avance explicite avec CPU figés continue les périphériques et SysTick sans simuler les signaux matériels utilisés par `DBGPAUSE`. Les accès MMIO étroits, alias W1C et délais APB restent hors couverture. Voir [VIRTUAL_TIME.md](VIRTUAL_TIME.md).

Le panneau **Périphériques** expose les registres et les bits de TICKS ainsi que l’état des timers. Les étapes de configuration d’une alarme figurent dans [BOOT_AND_PERIPHERALS.md](BOOT_AND_PERIPHERALS.md#activer-un-timer-sur-pico-2).

Les bases proviennent des références officielles figées dans [REFERENCES.md](REFERENCES.md). La cartographie présente des fenêtres de décodage, parfois avec des réserves ; elle ne certifie pas la validité de chaque adresse. Les changements de valeur sont surlignés entre rafraîchissements cohérents.

## Validation et travail restant

Avant de parler de compatibilité complète : validation différentielle instructions/flags/exceptions contre une référence indépendante et du silicium ; ROM et boot2 ; lancement multicœur ; horloges, resets et IRQ complètes ; périphériques Pico SDK ; Cortex-M33/ARMv8-M/FPU/sécurité ; tests de firmwares C++ à plusieurs niveaux d'optimisation ; modèles temporels et entrées externes.

Même après ces étapes, une réussite en simulation ne constitue pas une preuve universelle de fonctionnement matériel. Il faut tester le firmware sur sa cible avec ses périphériques et ses contraintes temporelles.

## Cartes sans fil

Les profils Pico W et Pico 2 W sélectionnent respectivement les modèles RP2040 et RP2350 existants. Le câblage et les capacités de carte sont décrits dans [BOARDS.md](BOARDS.md), sans décaler les adresses MMIO du SoC. Le CYW43 externe, ses GPIO, la LED radio et le réseau ne sont pas émulés. Ajouter ces profils ne garantit pas l’exécution des firmwares SDK W ni leur détection automatique depuis un ELF.
