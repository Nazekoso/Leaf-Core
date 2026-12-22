# -*- coding: utf-8 -*-
"""Source of the interface translations. Each row: Spanish key (exactly as written in the C++
literal, escapes included), English, French, German. Writes src/core/LangTable.inc.
Run: python tools/lang_table.py   (then build; the selftest checks every key is present)."""
import pathlib
R = r'''
ADMINISTRADOR|ADMINISTRATOR|ADMINISTRATEUR|ADMINISTRATOR
Ejecutándose como administrador|Running as administrator|Exécution en tant qu'administrateur|Wird als Administrator ausgeführt
Minimizar|Minimize|Réduire|Minimieren
Restaurar|Restore|Restaurer|Wiederherstellen
Maximizar|Maximize|Agrandir|Maximieren
Cerrar|Close|Fermer|Schließen
En curso: {0}|In progress: {0}|En cours : {0}|Läuft: {0}
Hay una operación en curso:\n\n{0}\n\nSi cierras ahora, la herramienta del sistema que se esté ejecutando seguirá trabajando en segundo plano hasta terminar. ¿Cerrar Leaf Core?|An operation is in progress:\n\n{0}\n\nIf you close now, the system tool that is running will keep working in the background until it finishes. Close Leaf Core?|Une opération est en cours :\n\n{0}\n\nSi vous fermez maintenant, l'outil système en cours d'exécution continuera en arrière-plan jusqu'à la fin. Fermer Leaf Core ?|Ein Vorgang läuft:\n\n{0}\n\nWenn du jetzt schließt, arbeitet das laufende Systemtool im Hintergrund weiter, bis es fertig ist. Leaf Core schließen?
No se pudo inicializar Direct2D/DirectComposition en este equipo.|Direct2D/DirectComposition could not be initialized on this PC.|Impossible d'initialiser Direct2D/DirectComposition sur cet ordinateur.|Direct2D/DirectComposition konnte auf diesem PC nicht initialisiert werden.
{0} liberados (aprox.)|{0} freed (approx.)|{0} libérés (env.)|{0} freigegeben (ca.)
{0} liberados|{0} freed|{0} libérés|{0} freigegeben
 archivo| file| fichier| Datei
 archivos| files| fichiers| Dateien
 eliminado| deleted| supprimé| gelöscht
 eliminados| deleted| supprimés| gelöscht
{0} de 1 archivo en uso se liberarán cuando se cierre la aplicación que lo usa.|{0} from 1 file in use will be freed when the app using it closes.|{0} d'un fichier utilisé seront libérés à la fermeture de l'application qui l'utilise.|{0} aus 1 verwendeten Datei werden freigegeben, wenn die App, die sie nutzt, geschlossen wird.
{0} de {1} archivos en uso se liberarán cuando se cierren las aplicaciones que los usan.|{0} from {1} files in use will be freed when the apps using them close.|{0} de {1} fichiers utilisés seront libérés à la fermeture des applications qui les utilisent.|{0} aus {1} verwendeten Dateien werden freigegeben, wenn die Apps, die sie nutzen, geschlossen werden.
No se pudieron eliminar: {0}|Could not delete: {0}|Suppression impossible : {0}|Nicht gelöscht: {0}
Limpieza|Cleanup|Nettoyage|Bereinigung
Elimina archivos temporales y libera espacio en disco.|Deletes temporary files and frees disk space.|Supprime les fichiers temporaires et libère de l'espace disque.|Löscht temporäre Dateien und gibt Speicherplatz frei.
Pulsa la hoja para detener la limpieza|Press the leaf to stop the cleanup|Appuyez sur la feuille pour arrêter le nettoyage|Auf das Blatt drücken, um die Bereinigung zu stoppen
Selecciona al menos una opción para limpiar.|Select at least one option to clean.|Sélectionnez au moins une option à nettoyer.|Wähle mindestens eine Option zum Bereinigen.
Finalizando limpieza...|Finishing cleanup...|Finalisation du nettoyage...|Bereinigung wird abgeschlossen...
No se pudo completar la limpieza|The cleanup could not be completed|Le nettoyage n'a pas pu être effectué|Die Bereinigung konnte nicht abgeschlossen werden
con omisiones|with skips|avec omissions|mit Auslassungen
Finalizar {0}|End {0}|Arrêter {0}|{0} beenden
Iniciar {0} con Windows|Start {0} with Windows|Lancer {0} avec Windows|{0} mit Windows starten
Activado: se abre al iniciar sesión.|On: opens when you sign in.|Activé : s'ouvre à l'ouverture de session.|Ein: wird bei der Anmeldung geöffnet.
Desactivado: no se abre al iniciar sesión.|Off: does not open when you sign in.|Désactivé : ne s'ouvre pas à l'ouverture de session.|Aus: wird bei der Anmeldung nicht geöffnet.
¿Finalizar {0}?|End {0}?|Arrêter {0} ?|{0} beenden?
PID {0}  \x00B7  {1} de memoria|PID {0}  \x00B7  {1} of memory|PID {0}  \x00B7  {1} de mémoire|PID {0}  \x00B7  {1} Arbeitsspeicher
Ubicación no disponible|Location not available|Emplacement non disponible|Speicherort nicht verfügbar
El programa se cerrará de inmediato, sin guardar: se perderá el trabajo no guardado en él.|The program will close at once without saving: any unsaved work in it will be lost.|Le programme se fermera immédiatement sans enregistrer : tout travail non enregistré sera perdu.|Das Programm wird sofort ohne Speichern geschlossen: nicht gespeicherte Arbeit darin geht verloren.
Finalizar|End task|Arrêter|Beenden
{0} se ha finalizado.|{0} has been ended.|{0} a été arrêté.|{0} wurde beendet.
{0} ya se había cerrado.|{0} had already closed.|{0} était déjà fermé.|{0} war bereits geschlossen.
No se finalizó {0}: no se concedieron permisos de administrador.|{0} was not ended: administrator permission was not granted.|{0} n'a pas été arrêté : l'autorisation administrateur n'a pas été accordée.|{0} wurde nicht beendet: Administratorrechte wurden nicht erteilt.
Windows protege {0}: no se puede finalizar.|Windows protects {0}: it cannot be ended.|Windows protège {0} : impossible de l'arrêter.|Windows schützt {0}: kann nicht beendet werden.
Windows denegó el acceso a {0}, incluso como administrador.|Windows denied access to {0}, even as administrator.|Windows a refusé l'accès à {0}, même en tant qu'administrateur.|Windows hat den Zugriff auf {0} verweigert, auch als Administrator.
Windows denegó el acceso a {0}.|Windows denied access to {0}.|Windows a refusé l'accès à {0}.|Windows hat den Zugriff auf {0} verweigert.
No se pudo finalizar {0} (error {1}).|{0} could not be ended (error {1}).|Impossible d'arrêter {0} (erreur {1}).|{0} konnte nicht beendet werden (Fehler {1}).
Finalización de un proceso|Ending a process|Arrêt d'un processus|Beenden eines Prozesses
Proceso del núcleo de Windows: no se puede finalizar.|Windows kernel process: it cannot be ended.|Processus du noyau Windows : impossible de l'arrêter.|Windows-Kernelprozess: kann nicht beendet werden.
Es Leaf Core: ciérralo desde su ventana.|This is Leaf Core: close it from its window.|C'est Leaf Core : fermez-le depuis sa fenêtre.|Das ist Leaf Core: über sein Fenster schließen.
Windows lo marca como proceso crítico: finalizarlo detendría el sistema.|Windows marks it as a critical process: ending it would stop the system.|Windows le marque comme processus critique : l'arrêter bloquerait le système.|Windows kennzeichnet ihn als kritischen Prozess: Beenden würde das System anhalten.
Proceso esencial de Windows: Leaf Core no lo finaliza.|Essential Windows process: Leaf Core does not end it.|Processus essentiel de Windows : Leaf Core ne l'arrête pas.|Wichtiger Windows-Prozess: Leaf Core beendet ihn nicht.
Windows protege este proceso: no se puede consultar ni finalizar.|Windows protects this process: it cannot be queried or ended.|Windows protège ce processus : impossible de le consulter ou de l'arrêter.|Windows schützt diesen Prozess: kann weder abgefragt noch beendet werden.
Temperatura del procesador (Tctl/Tdie), leída del sensor con el controlador PawnIO.|Processor temperature (Tctl/Tdie), read from the sensor through the PawnIO driver.|Température du processeur (Tctl/Tdie), lue sur le capteur via le pilote PawnIO.|Prozessortemperatur (Tctl/Tdie), über den PawnIO-Treiber vom Sensor gelesen.
Para leer la temperatura de la CPU hace falta el controlador PawnIO, instalado aparte, y permisos de administrador. Compatible con procesadores AMD Ryzen.|Reading the CPU temperature needs the PawnIO driver, installed separately, and administrator rights. Works with AMD Ryzen processors.|La lecture de la température du processeur nécessite le pilote PawnIO, installé séparément, et des droits d'administrateur. Compatible avec les processeurs AMD Ryzen.|Zum Lesen der CPU-Temperatur werden der separat installierte PawnIO-Treiber und Administratorrechte benötigt. Unterstützt AMD-Ryzen-Prozessoren.
{0} de {1}|{0} of {1}|{0} sur {1}|{0} von {1}
Libre: {0}|Free: {0}|Libre : {0}|Frei: {0}
Vídeo: {0} de {1}|Video: {0} of {1}|Vidéo : {0} sur {1}|Video: {0} von {1}
Buscar por nombre o PID|Search by name or PID|Rechercher par nom ou PID|Nach Name oder PID suchen
Buscar procesos|Search processes|Rechercher des processus|Prozesse durchsuchen
Ningún proceso coincide|No process matches|Aucun processus ne correspond|Kein Prozess entspricht der Suche
Finalizar tarea|End task|Fin de tâche|Task beenden
Abrir ubicación|Open location|Ouvrir l’emplacement|Speicherort öffnen
Selecciona un proceso de la lista.|Select a process in the list.|Sélectionnez un processus dans la liste.|Wähle einen Prozess in der Liste.
Abre el desinstalador de {0}, con su propio asistente.|Opens the uninstaller of {0}, with its own wizard.|Ouvre le programme de désinstallation de {0}, avec son propre assistant.|Öffnet das Deinstallationsprogramm von {0} mit seinem eigenen Assistenten.
No hay una aplicación instalada con desinstalador para este programa.|There is no installed application with an uninstaller for this program.|Aucune application installée avec un programme de désinstallation pour ce programme.|Für dieses Programm gibt es keine installierte Anwendung mit Deinstallationsprogramm.
Se inicia con Windows como «{0}».|It starts with Windows as “{0}”.|Elle démarre avec Windows sous le nom « {0} ».|Startet mit Windows als „{0}“.
Unidades|Drives|Lecteurs|Laufwerke
La unidad informa de un fallo inminente (SMART).|The drive reports an imminent failure (SMART).|Le lecteur signale une panne imminente (SMART).|Das Laufwerk meldet einen bevorstehenden Ausfall (SMART).
La unidad informa de que su fiabilidad está degradada.|The drive reports that its reliability is degraded.|Le lecteur signale que sa fiabilité est dégradée.|Das Laufwerk meldet eine verminderte Zuverlässigkeit.
La unidad se ha puesto en modo de solo lectura.|The drive has switched to read-only mode.|Le lecteur est passé en mode lecture seule.|Das Laufwerk ist in den Nur-Lese-Modus gewechselt.
La reserva de bloques de repuesto está por debajo del mínimo.|The spare block reserve is below the minimum.|La réserve de blocs de rechange est sous le minimum.|Die Reserve an Ersatzblöcken liegt unter dem Minimum.
La unidad ha superado su temperatura de trabajo.|The drive has exceeded its operating temperature.|Le lecteur a dépassé sa température de fonctionnement.|Das Laufwerk hat seine Betriebstemperatur überschritten.
Hay sectores que no se pueden leer.|Some sectors cannot be read.|Certains secteurs sont illisibles.|Einige Sektoren können nicht gelesen werden.
Muchos sectores dañados se han sustituido por otros de reserva.|Many damaged sectors have been replaced by spare ones.|De nombreux secteurs endommagés ont été remplacés par des secteurs de réserve.|Viele beschädigte Sektoren wurden durch Reservesektoren ersetzt.
Algunos sectores dañados se han sustituido por otros de reserva.|Some damaged sectors have been replaced by spare ones.|Quelques secteurs endommagés ont été remplacés par des secteurs de réserve.|Einige beschädigte Sektoren wurden durch Reservesektoren ersetzt.
La unidad ha registrado errores de lectura o escritura.|The drive has logged read or write errors.|Le lecteur a enregistré des erreurs de lecture ou d'écriture.|Das Laufwerk hat Lese- oder Schreibfehler protokolliert.
La vida útil estimada está casi agotada.|The estimated lifespan is almost used up.|La durée de vie estimée est presque épuisée.|Die geschätzte Lebensdauer ist fast erschöpft.
Queda poca vida útil estimada.|Little estimated lifespan remains.|Il reste peu de durée de vie estimée.|Es bleibt nur noch wenig geschätzte Lebensdauer.
Quedan pocos bloques de repuesto.|Few spare blocks remain.|Il reste peu de blocs de rechange.|Es sind nur noch wenige Ersatzblöcke übrig.
La temperatura es alta.|The temperature is high.|La température est élevée.|Die Temperatur ist hoch.
Disco duro (HDD)|Hard disk (HDD)|Disque dur (HDD)|Festplatte (HDD)
SSD SATA|SATA SSD|SSD SATA|SATA-SSD
SSD NVMe|NVMe SSD|SSD NVMe|NVMe-SSD
SSD|SSD|SSD|SSD
Tipo desconocido|Unknown type|Type inconnu|Unbekannter Typ
Salud, espacio y mantenimiento de tus discos.|Health, space and maintenance of your disks.|Santé, espace et entretien de vos disques.|Zustand, Speicherplatz und Wartung Ihrer Laufwerke.
SANANDO...|HEALING...|RÉPARATION...|WIRD GEHEILT...
SANAR UNIDADES|HEAL DRIVES|SOIGNER LES LECTEURS|LAUFWERKE HEILEN
Diagnostica, repara con tu permiso, optimiza y verifica todas las unidades compatibles.|Diagnoses, repairs with your permission, optimizes and verifies every compatible drive.|Diagnostique, répare avec votre accord, optimise et vérifie tous les lecteurs compatibles.|Diagnostiziert, repariert mit Ihrer Zustimmung, optimiert und prüft alle kompatiblen Laufwerke.
La salud de los discos y su mantenimiento necesitan permisos de administrador.|Disk health and maintenance need administrator rights.|La santé et l'entretien des disques nécessitent des droits d'administrateur.|Laufwerkszustand und Wartung erfordern Administratorrechte.
Leyendo el estado de las unidades...|Reading the state of the drives...|Lecture de l'état des lecteurs...|Zustand der Laufwerke wird gelesen...
Leyendo la salud de {0}|Reading the health of {0}|Lecture de la santé de {0}|Zustand von {0} wird gelesen
Salud: la unidad muestra señales de fallo. Haz una copia de seguridad cuanto antes.|Health: the drive shows signs of failure. Back it up as soon as possible.|Santé : le lecteur montre des signes de défaillance. Sauvegardez-le au plus vite.|Zustand: Das Laufwerk zeigt Anzeichen eines Ausfalls. Sichern Sie es so bald wie möglich.
Salud: hay indicadores que conviene vigilar.|Health: some indicators are worth watching.|Santé : certains indicateurs sont à surveiller.|Zustand: Einige Werte sollten beobachtet werden.
Salud: correcta.|Health: good.|Santé : bonne.|Zustand: gut.
Esperando tu confirmación para reparar...|Waiting for your confirmation to repair...|En attente de votre confirmation pour réparer...|Warten auf Ihre Bestätigung zur Reparatur...
Hay unidades que necesitan reparación. Confirma cómo continuar.|Some drives need repair. Confirm how to continue.|Des lecteurs doivent être réparés. Confirmez comment continuer.|Einige Laufwerke müssen repariert werden. Bestätigen Sie, wie es weitergehen soll.
Comprobando el resultado...|Checking the result...|Vérification du résultat...|Ergebnis wird geprüft...
Sanado detenido.|Healing stopped.|Soin arrêté.|Heilung gestoppt.
Sanado detenido: las operaciones ya hechas se mantienen.|Healing stopped: the operations already done are kept.|Soin arrêté : les opérations déjà effectuées sont conservées.|Heilung gestoppt: Bereits ausgeführte Vorgänge bleiben erhalten.
Sanado terminado: 1 punto requiere tu atención.|Healing finished: 1 item needs your attention.|Soin terminé : 1 point demande votre attention.|Heilung beendet: 1 Punkt erfordert Ihre Aufmerksamkeit.
Sanado terminado: {0} puntos requieren tu atención.|Healing finished: {0} items need your attention.|Soin terminé : {0} points demandent votre attention.|Heilung beendet: {0} Punkte erfordern Ihre Aufmerksamkeit.
Sanado terminado: queda trabajo pendiente del próximo reinicio.|Healing finished: some work waits for the next restart.|Soin terminé : du travail attend le prochain redémarrage.|Heilung beendet: Einige Arbeiten warten auf den nächsten Neustart.
Sanado terminado: todas las unidades están en buen estado.|Healing finished: all drives are in good shape.|Soin terminé : tous les lecteurs sont en bon état.|Heilung beendet: Alle Laufwerke sind in gutem Zustand.
Fase {0} de 4: {1}|Phase {0} of 4: {1}|Phase {0} sur 4 : {1}|Phase {0} von 4: {1}
Detener|Stop|Arrêter|Stoppen
Deteniendo al terminar la operación en curso...|Stopping when the current operation ends...|Arrêt à la fin de l'opération en cours...|Wird nach dem laufenden Vorgang gestoppt...
Termina la operación en curso y no empieza ninguna más.|Finishes the current operation and starts no more.|Termine l'opération en cours et n'en lance plus aucune.|Beendet den laufenden Vorgang und startet keinen weiteren.
Buscando unidades...|Looking for drives...|Recherche des lecteurs...|Laufwerke werden gesucht...
No se encontró ninguna unidad.|No drive was found.|Aucun lecteur trouvé.|Kein Laufwerk gefunden.
{0}, {1}: salud {2}|{0}, {1}: health {2}|{0}, {1} : santé {2}|{0}, {1}: Zustand {2}
Unidad|Drive|Lecteur|Laufwerk
Disco {0}|Disk {0}|Disque {0}|Datenträger {0}
Temperatura|Temperature|Température|Temperatur
Vida útil estimada|Estimated lifespan|Durée de vie estimée|Geschätzte Lebensdauer
Sectores reasignados|Reallocated sectors|Secteurs réalloués|Neu zugewiesene Sektoren
Horas de uso|Hours of use|Heures d'utilisation|Betriebsstunden
Datos escritos|Data written|Données écrites|Geschriebene Daten
Sectores pendientes|Pending sectors|Secteurs en attente|Ausstehende Sektoren
Sin volúmenes con letra de unidad.|No volumes with a drive letter.|Aucun volume avec une lettre de lecteur.|Keine Volumes mit Laufwerksbuchstaben.
Disco local|Local disk|Disque local|Lokaler Datenträger
{0} libres de {1}|{0} free of {1}|{0} libres sur {1}|{0} frei von {1}
{0} % usado|{0} % used|{0} % utilisé|{0} % belegt
Windows|Windows|Windows|Windows
{0}: se repara ahora. Durante unos segundos no se podrá usar; cierra los archivos abiertos en esa unidad.|{0}: repaired now. It will be unavailable for a few seconds; close any files open on that drive.|{0} : réparé maintenant. Il sera indisponible quelques secondes ; fermez les fichiers ouverts sur ce lecteur.|{0}: wird jetzt repariert. Es ist einige Sekunden nicht verfügbar; schließen Sie geöffnete Dateien auf diesem Laufwerk.
{0}: se reparará en el próximo reinicio. Leaf Core no reiniciará el equipo.|{0}: repaired at the next restart. Leaf Core will not restart the computer.|{0} : réparé au prochain redémarrage. Leaf Core ne redémarrera pas l'ordinateur.|{0}: wird beim nächsten Neustart repariert. Leaf Core startet den Computer nicht neu.
Una de estas unidades muestra señales de fallo: haz una copia de seguridad antes de reparar.|One of these drives shows signs of failure: back it up before repairing.|L'un de ces lecteurs montre des signes de défaillance : sauvegardez-le avant de réparer.|Eines dieser Laufwerke zeigt Anzeichen eines Ausfalls: Sichern Sie es vor der Reparatur.
No se borra ni se formatea nada.|Nothing is deleted or formatted.|Rien n'est supprimé ni formaté.|Nichts wird gelöscht oder formatiert.
¿Reparar las unidades con errores?|Repair the drives with errors?|Réparer les lecteurs avec des erreurs ?|Laufwerke mit Fehlern reparieren?
El análisis encontró errores en el sistema de archivos.|The scan found file system errors.|L'analyse a trouvé des erreurs dans le système de fichiers.|Die Prüfung hat Fehler im Dateisystem gefunden.
Omitir|Skip|Ignorer|Überspringen
Sanar unidades|Heal drives|Soigner les lecteurs|Laufwerke heilen
Diagnóstico|Diagnosis|Diagnostic|Diagnose
Reparación|Repair|Réparation|Reparatur
Optimización|Optimization|Optimisation|Optimierung
Verificación|Verification|Vérification|Überprüfung
{0} Windows ya tiene programada su comprobación al reiniciar.|{0} Windows already has its check scheduled for the next restart.|{0} Windows a déjà programmé sa vérification au redémarrage.|{0} Windows hat die Prüfung bereits für den Neustart geplant.
{0} sistema de archivos {1}: no admite la comprobación en línea.|{0} {1} file system: online checking is not supported.|{0} système de fichiers {1} : la vérification en ligne n'est pas prise en charge.|{0} Dateisystem {1}: Onlineprüfung wird nicht unterstützt.
Comprobando el sistema de archivos de {0}|Checking the file system of {0}|Vérification du système de fichiers de {0}|Dateisystem von {0} wird geprüft
{0} no se pudo comprobar (error {1}).|{0} could not be checked (error {1}).|{0} n'a pas pu être vérifié (erreur {1}).|{0} konnte nicht geprüft werden (Fehler {1}).
{0} sistema de archivos sin errores.|{0} file system without errors.|{0} système de fichiers sans erreur.|{0} Dateisystem ohne Fehler.
{0} se encontraron errores y Windows los corrigió sin desmontar la unidad.|{0} errors were found and Windows fixed them without dismounting the drive.|{0} des erreurs ont été trouvées et Windows les a corrigées sans démonter le lecteur.|{0} Fehler wurden gefunden und von Windows ohne Trennen des Laufwerks behoben.
{0} hay errores que necesitan una reparación sin conexión.|{0} has errors that need an offline repair.|{0} contient des erreurs qui nécessitent une réparation hors ligne.|{0} hat Fehler, die eine Offline-Reparatur erfordern.
{0} hay errores que necesitan una reparación breve.|{0} has errors that need a short repair.|{0} contient des erreurs qui nécessitent une courte réparation.|{0} hat Fehler, die eine kurze Reparatur erfordern.
{0} ya había otra comprobación en curso.|{0} another check was already running.|{0} une autre vérification était déjà en cours.|{0} Eine andere Prüfung lief bereits.
{0} la comprobación no pudo completarse; vuelve a intentarlo más tarde.|{0} the check could not finish; try again later.|{0} la vérification n'a pas pu aboutir ; réessayez plus tard.|{0} Die Prüfung konnte nicht abgeschlossen werden; versuchen Sie es später erneut.
{0} reparación omitida: los errores siguen ahí.|{0} repair skipped: the errors remain.|{0} réparation ignorée : les erreurs subsistent.|{0} Reparatur übersprungen: Die Fehler bleiben bestehen.
Programando la reparación de {0} para el próximo reinicio|Scheduling the repair of {0} for the next restart|Programmation de la réparation de {0} au prochain redémarrage|Reparatur von {0} wird für den nächsten Neustart geplant
{0} se reparará en el próximo reinicio de Windows.|{0} will be repaired at the next Windows restart.|{0} sera réparé au prochain redémarrage de Windows.|{0} wird beim nächsten Windows-Neustart repariert.
{0} no se pudo programar la reparación (error {1}).|{0} the repair could not be scheduled (error {1}).|{0} la réparation n'a pas pu être programmée (erreur {1}).|{0} Die Reparatur konnte nicht geplant werden (Fehler {1}).
Reparando {0} (inaccesible unos segundos)|Repairing {0} (unavailable for a few seconds)|Réparation de {0} (indisponible quelques secondes)|{0} wird repariert (einige Sekunden nicht verfügbar)
{0} errores reparados.|{0} errors repaired.|{0} erreurs réparées.|{0} Fehler repariert.
{0} no se pudo reparar ahora; se reparará en el próximo reinicio.|{0} could not be repaired now; it will be repaired at the next restart.|{0} n'a pas pu être réparé maintenant ; il le sera au prochain redémarrage.|{0} konnte jetzt nicht repariert werden; die Reparatur erfolgt beim nächsten Neustart.
{0} no se pudo reparar (error {1}).|{0} could not be repaired (error {1}).|{0} n'a pas pu être réparé (erreur {1}).|{0} konnte nicht repariert werden (Fehler {1}).
{0} optimización omitida: tipo de unidad no compatible.|{0} optimization skipped: drive type not supported.|{0} optimisation ignorée : type de lecteur non pris en charge.|{0} Optimierung übersprungen: Laufwerkstyp nicht unterstützt.
{0} optimización omitida para no forzar una unidad con señales de fallo.|{0} optimization skipped so as not to strain a drive showing signs of failure.|{0} optimisation ignorée pour ne pas solliciter un lecteur qui montre des signes de défaillance.|{0} Optimierung übersprungen, um ein Laufwerk mit Ausfallanzeichen nicht zu belasten.
Analizando la fragmentación de {0}|Analyzing the fragmentation of {0}|Analyse de la fragmentation de {0}|Fragmentierung von {0} wird analysiert
{0} no necesita desfragmentarse.|{0} does not need defragmenting.|{0} n'a pas besoin d'être défragmenté.|{0} muss nicht defragmentiert werden.
{0} no se pudo analizar la fragmentación.|{0} the fragmentation could not be analyzed.|{0} la fragmentation n'a pas pu être analysée.|{0} Die Fragmentierung konnte nicht analysiert werden.
Desfragmentando {0} (puede tardar)|Defragmenting {0} (may take a while)|Défragmentation de {0} (peut prendre du temps)|{0} wird defragmentiert (kann dauern)
{0} desfragmentada.|{0} defragmented.|{0} défragmenté.|{0} defragmentiert.
{0} no se pudo desfragmentar (código {1}).|{0} could not be defragmented (code {1}).|{0} n'a pas pu être défragmenté (code {1}).|{0} konnte nicht defragmentiert werden (Code {1}).
{0} ya optimizada hoy: no hace falta TRIM.|{0} already optimized today: no TRIM needed.|{0} déjà optimisé aujourd'hui : TRIM inutile.|{0} heute bereits optimiert: kein TRIM nötig.
{0} ya optimizada hace {1} días: no hace falta TRIM.|{0} already optimized {1} days ago: no TRIM needed.|{0} déjà optimisé il y a {1} jours : TRIM inutile.|{0} vor {1} Tagen bereits optimiert: kein TRIM nötig.
Enviando TRIM a {0}|Sending TRIM to {0}|Envoi du TRIM à {0}|TRIM wird an {0} gesendet
{0} TRIM completado.|{0} TRIM completed.|{0} TRIM terminé.|{0} TRIM abgeschlossen.
{0} no se pudo completar el TRIM (código {1}).|{0} the TRIM could not be completed (code {1}).|{0} le TRIM n'a pas pu aboutir (code {1}).|{0} TRIM konnte nicht abgeschlossen werden (Code {1}).
Comprobando de nuevo {0}|Checking {0} again|Nouvelle vérification de {0}|{0} wird erneut geprüft
{0} verificada: ya no hay errores.|{0} verified: no errors remain.|{0} vérifié : plus aucune erreur.|{0} geprüft: Keine Fehler mehr.
{0} siguen quedando errores tras la reparación.|{0} errors remain after the repair.|{0} des erreurs subsistent après la réparation.|{0} Nach der Reparatur bleiben Fehler bestehen.
Unidades analizadas|Drives analyzed|Lecteurs analysés|Analysierte Laufwerke
Problemas encontrados|Problems found|Problèmes trouvés|Gefundene Probleme
Problemas corregidos|Problems fixed|Problèmes corrigés|Behobene Probleme
Operaciones completadas|Operations completed|Opérations terminées|Abgeschlossene Vorgänge
Requieren atención|Need attention|Demandent attention|Erfordern Aufmerksamkeit
Pendientes de reinicio|Pending restart|En attente de redémarrage|Warten auf Neustart
Buena|Good|Bonne|Gut
Vigilar|Watch|À surveiller|Beobachten
Requiere atención|Needs attention|Demande attention|Erfordert Aufmerksamkeit
Sin datos de salud|No health data|Aucune donnée de santé|Keine Zustandsdaten
Pulsa la hoja para iniciar la limpieza|Press the leaf to start the cleanup|Appuyez sur la feuille pour lancer le nettoyage|Auf das Blatt drücken, um die Bereinigung zu starten
Deteniendo limpieza|Stopping cleanup|Arrêt du nettoyage|Bereinigung wird gestoppt
Detener limpieza|Stop cleanup|Arrêter le nettoyage|Bereinigung stoppen
Iniciar limpieza|Start cleanup|Lancer le nettoyage|Bereinigung starten
Detiene la limpieza después del archivo actual. Lo ya eliminado no se recupera.|Stops the cleanup after the current file. What was already deleted is not restored.|Arrête le nettoyage après le fichier en cours. Ce qui a déjà été supprimé n'est pas restauré.|Stoppt die Bereinigung nach der aktuellen Datei. Bereits Gelöschtes wird nicht wiederhergestellt.
Ejecuta en orden las opciones marcadas.|Runs the checked options in order.|Exécute dans l'ordre les options cochées.|Führt die markierten Optionen der Reihe nach aus.
Deteniendo la limpieza...|Stopping the cleanup...|Arrêt du nettoyage...|Bereinigung wird gestoppt...
Deteniendo la limpieza|Stopping the cleanup|Arrêt du nettoyage|Bereinigung wird gestoppt
Comando original del BAT: {0}|Original BAT command: {0}|Commande BAT d'origine : {0}|Ursprünglicher BAT-Befehl: {0}
En cola|Queued|En file d'attente|In Warteschlange
En curso|In progress|En cours|Läuft
Completado|Completed|Terminé|Abgeschlossen
Con omisiones|With skips|Avec omissions|Mit Auslassungen
Error|Error|Erreur|Fehler
Abierto|Opened|Ouvert|Geöffnet
Cancelado|Cancelled|Annulé|Abgebrochen
Requiere admin|Needs admin|Admin requis|Admin nötig
Analizando contenido...|Analyzing contents...|Analyse du contenu...|Inhalt wird analysiert...
Omitido: requiere administrador.|Skipped: needs administrator.|Ignoré : administrateur requis.|Übersprungen: Administrator erforderlich.
Requiere administrador.|Needs administrator.|Administrateur requis.|Administrator erforderlich.
Reiniciar como admin|Restart as admin|Redémarrer en admin|Als Admin neu starten
Reiniciar como administrador|Restart as administrator|Redémarrer en tant qu'administrateur|Als Administrator neu starten
Estado: {0}|Status: {0}|État : {0}|Status: {0}
Preparando limpieza...|Preparing cleanup...|Préparation du nettoyage...|Bereinigung wird vorbereitet...
Acceso denegado a la carpeta.|Access to the folder was denied.|Accès au dossier refusé.|Zugriff auf den Ordner verweigert.
No se pudo abrir la carpeta.|The folder could not be opened.|Impossible d'ouvrir le dossier.|Der Ordner konnte nicht geöffnet werden.
La carpeta no existe o no es una carpeta Temp válida.|The folder does not exist or is not a valid Temp folder.|Le dossier n'existe pas ou n'est pas un dossier Temp valide.|Der Ordner existiert nicht oder ist kein gültiger Temp-Ordner.
Vaciando la papelera de reciclaje...|Emptying the Recycle Bin...|Vidage de la corbeille...|Papierkorb wird geleert...
La papelera ya estaba vacía.|The Recycle Bin was already empty.|La corbeille était déjà vide.|Der Papierkorb war bereits leer.
Papelera vaciada.|Recycle Bin emptied.|Corbeille vidée.|Papierkorb geleert.
Windows no informó de su contenido ({0}): sin recuento.|Windows did not report its contents ({0}): no count.|Windows n'a pas indiqué son contenu ({0}) : pas de décompte.|Windows hat den Inhalt nicht gemeldet ({0}): keine Zählung.
No se pudo consultar ni vaciar la papelera.|The Recycle Bin could not be queried or emptied.|Impossible d'interroger ou de vider la corbeille.|Der Papierkorb konnte weder abgefragt noch geleert werden.
Consulta {0}  \x00B7  vaciado {1}|Query {0}  \x00B7  empty {1}|Requête {0}  \x00B7  vidage {1}|Abfrage {0}  \x00B7  Leeren {1}
 elemento eliminado| item deleted| élément supprimé| Element gelöscht
 elementos eliminados| items deleted| éléments supprimés| Elemente gelöscht
No se eliminó ningún elemento.|No items were deleted.|Aucun élément n'a été supprimé.|Es wurden keine Elemente gelöscht.
No se pudo vaciar por completo ({0}).|It could not be emptied completely ({0}).|Impossible de la vider entièrement ({0}).|Konnte nicht vollständig geleert werden ({0}).
Abriendo el Liberador de espacio...|Opening Disk Cleanup...|Ouverture du Nettoyage de disque...|Datenträgerbereinigung wird geöffnet...
Cleanmgr se ha abierto en su propia ventana.|Cleanmgr opened in its own window.|Cleanmgr s'est ouvert dans sa propre fenêtre.|Cleanmgr wurde in einem eigenen Fenster geöffnet.
No se pudo abrir Cleanmgr.|Cleanmgr could not be opened.|Impossible d'ouvrir Cleanmgr.|Cleanmgr konnte nicht geöffnet werden.
Código de error {0}|Error code {0}|Code d'erreur {0}|Fehlercode {0}
No se ejecutó: limpieza detenida.|Not run: cleanup stopped.|Non exécuté : nettoyage arrêté.|Nicht ausgeführt: Bereinigung gestoppt.
Limpieza detenida|Cleanup stopped|Nettoyage arrêté|Bereinigung gestoppt
se liberaron aprox. {0}|about {0} freed|env. {0} libérés|ca. {0} freigegeben
se liberaron {0}|{0} freed|{0} libérés|{0} freigegeben
Se liberaron aprox. {0}|About {0} freed|Env. {0} libérés|Ca. {0} freigegeben
Se liberaron {0}|{0} freed|{0} libérés|{0} freigegeben
Limpieza terminada|Cleanup finished|Nettoyage terminé|Bereinigung abgeschlossen
No había nada que eliminar|There was nothing to delete|Il n'y avait rien à supprimer|Es gab nichts zu löschen
revisa los detalles|check the details|consultez les détails|Details prüfen
Temporales del usuario|User temporary files|Fichiers temporaires de l'utilisateur|Temporäre Benutzerdateien
Temporales de Windows|Windows temporary files|Fichiers temporaires de Windows|Temporäre Windows-Dateien
Papelera de reciclaje|Recycle Bin|Corbeille|Papierkorb
Todas las unidades, sin confirmación|All drives, no confirmation|Tous les lecteurs, sans confirmation|Alle Laufwerke, ohne Bestätigung
Liberador de espacio (Cleanmgr)|Disk Cleanup (Cleanmgr)|Nettoyage de disque (Cleanmgr)|Datenträgerbereinigung (Cleanmgr)
Se abre al terminar las demás limpiezas|Opens when the other cleanups finish|S'ouvre à la fin des autres nettoyages|Öffnet sich nach den anderen Bereinigungen
Limpieza de archivos temporales|Temporary file cleanup|Nettoyage des fichiers temporaires|Bereinigung temporärer Dateien
Reparar Windows|Repair Windows|Réparer Windows|Windows reparieren
Cuatro comprobaciones en orden, cada una espera a que termine la anterior.|Four checks in order; each waits for the previous one to finish.|Quatre vérifications dans l'ordre ; chacune attend la fin de la précédente.|Vier Prüfungen nacheinander; jede wartet auf das Ende der vorherigen.
REPARANDO...|REPAIRING...|RÉPARATION...|REPARATUR LÄUFT...
REPARAR WINDOWS|REPAIR WINDOWS|RÉPARER WINDOWS|WINDOWS REPARIEREN
SFC y DISM necesitan permisos de administrador.|SFC and DISM need administrator rights.|SFC et DISM nécessitent des droits d'administrateur.|SFC und DISM benötigen Administratorrechte.
Leaf Core se volverá a abrir con elevación (UAC) en esta misma pantalla.|Leaf Core will reopen elevated (UAC) on this same screen.|Leaf Core se rouvrira avec élévation (UAC) sur ce même écran.|Leaf Core wird mit erhöhten Rechten (UAC) auf dieser Seite neu geöffnet.
Se volverá a abrir con elevación (UAC) aquí mismo.|It will reopen elevated (UAC) right here.|Réouverture avec élévation (UAC) ici même.|Wird hier mit erhöhten Rechten (UAC) neu geöffnet.
En espera|Waiting|En attente|Wartet
Correcto|Succeeded|Réussi|Erfolgreich
Con errores|With errors|Avec erreurs|Mit Fehlern
Pendiente|Pending|En suspens|Ausstehend
Paso {0}: {1}|Step {0}: {1}|Étape {0} : {1}|Schritt {0}: {1}
No se pudo iniciar (error {0}).|Could not start (error {0}).|Démarrage impossible (erreur {0}).|Start nicht möglich (Fehler {0}).
Código de salida {0}|Exit code {0}|Code de sortie {0}|Exitcode {0}
Reparación terminada con errores: {0} de 4 operaciones correctas. Revisa los detalles.|Repair finished with errors: {0} of 4 operations succeeded. Check the details.|Réparation terminée avec des erreurs : {0} opérations sur 4 réussies. Consultez les détails.|Reparatur mit Fehlern beendet: {0} von 4 Vorgängen erfolgreich. Details prüfen.
Reparación terminada: las 4 operaciones finalizaron correctamente.|Repair finished: all 4 operations completed successfully.|Réparation terminée : les 4 opérations ont réussi.|Reparatur beendet: Alle 4 Vorgänge waren erfolgreich.
Reparación de Windows (SFC / DISM)|Windows repair (SFC / DISM)|Réparation de Windows (SFC / DISM)|Windows-Reparatur (SFC / DISM)
Volver|Back|Retour|Zurück
Ajustes|Settings|Paramètres|Einstellungen
Los cambios se aplican y se guardan al momento.|Changes apply and are saved instantly.|Les modifications s'appliquent et sont enregistrées immédiatement.|Änderungen werden sofort übernommen und gespeichert.
Apariencia|Appearance|Apparence|Darstellung
Idioma|Language|Langue|Sprache
Temas estacionales|Seasonal themes|Thèmes saisonniers|Jahreszeiten-Designs
Modo de apariencia|Appearance mode|Mode d'affichage|Darstellungsmodus
Idioma de la aplicación|App language|Langue de l'application|App-Sprache
Se aplica al momento en toda la aplicación.|Applies instantly across the whole app.|S'applique immédiatement dans toute l'application.|Gilt sofort in der ganzen App.
Como Windows|Same as Windows|Comme Windows|Wie Windows
Ahora: {0}|Now: {0}|Actuellement : {0}|Aktuell: {0}
Los mensajes de SFC, DISM y WinGet los escribe Windows y se muestran en el idioma del sistema.|SFC, DISM and WinGet messages are written by Windows and appear in the system language.|Les messages de SFC, DISM et WinGet sont écrits par Windows et s'affichent dans la langue du système.|Meldungen von SFC, DISM und WinGet stammen von Windows und erscheinen in der Systemsprache.
Tema {0}|{0} theme|Thème {0}|Design {0}
Modo {0}|{0} mode|Mode {0}|Modus {0}
Sigue el modo claro u oscuro de Windows.|Follows the Windows light or dark mode.|Suit le mode clair ou sombre de Windows.|Folgt dem hellen oder dunklen Modus von Windows.
No hay una actualización aplicable|No applicable update|Aucune mise à jour applicable|Kein passendes Update
El hash del instalador no coincide|Installer hash does not match|Le hachage du programme d'installation ne correspond pas|Installer-Hash stimmt nicht überein
Paquete no encontrado|Package not found|Paquet introuvable|Paket nicht gefunden
Requiere permisos de administrador|Needs administrator rights|Droits d'administrateur requis|Administratorrechte erforderlich
Se requiere reiniciar para terminar|A restart is needed to finish|Un redémarrage est nécessaire pour terminer|Zum Abschließen ist ein Neustart nötig
La aplicación está en uso|The app is in use|L'application est en cours d'utilisation|Die App wird verwendet
Ya hay otra instalación en curso|Another installation is already in progress|Une autre installation est déjà en cours|Eine andere Installation läuft bereits
Error {0}|Error {0}|Erreur {0}|Fehler {0}
Actualizaciones|Updates|Mises à jour|Updates
Buscar de nuevo|Search again|Rechercher à nouveau|Erneut suchen
Seleccionar todas|Select all|Tout sélectionner|Alle auswählen
Deseleccionar todas|Deselect all|Tout désélectionner|Auswahl aufheben
Actualizar todo|Update all|Tout mettre à jour|Alle aktualisieren
Actualizar seleccionadas ({0})|Update selected ({0})|Mettre à jour la sélection ({0})|Auswahl aktualisieren ({0})
Deteniendo...|Stopping...|Arrêt...|Wird gestoppt...
Detener tras la actual|Stop after current|Arrêter après l'actuelle|Nach dem aktuellen stoppen
Cancelando...|Cancelling...|Annulation...|Wird abgebrochen...
Cancelar|Cancel|Annuler|Abbrechen
Cerrar aviso|Dismiss notice|Fermer l'avis|Hinweis schließen
Todo está al día|Everything is up to date|Tout est à jour|Alles ist aktuell
Buscando actualizaciones...|Searching for updates...|Recherche de mises à jour...|Suche nach Updates...
 actualización disponible| update available| mise à jour disponible| Update verfügbar
 actualizaciones disponibles| updates available| mises à jour disponibles| Updates verfügbar
Actualizando aplicación...|Updating app...|Mise à jour de l'application...|App wird aktualisiert...
Seleccionar {0}|Select {0}|Sélectionner {0}|{0} auswählen
Sin información suficiente|Not enough information|Informations insuffisantes|Zu wenige Informationen
Actualizando|Updating|Mise à jour|Wird aktualisiert
Actualizada|Updated|Mise à jour|Aktualisiert
Fallida|Failed|Échec|Fehlgeschlagen
Cancelada|Cancelled|Annulée|Abgebrochen
Disponible|Available|Disponible|Verfügbar
Sin información suficiente: no se actualizará automáticamente.|Not enough information: it will not be updated automatically.|Informations insuffisantes : pas de mise à jour automatique.|Zu wenige Informationen: wird nicht automatisch aktualisiert.
En cola.|Queued.|En file d'attente.|In Warteschlange.
Actualizando.|Updating.|Mise à jour en cours.|Wird aktualisiert.
Actualizada.|Updated.|Mise à jour effectuée.|Aktualisiert.
Fallida: {0}|Failed: {0}|Échec : {0}|Fehlgeschlagen: {0}
Cancelada: {0}|Cancelled: {0}|Annulée : {0}|Abgebrochen: {0}
Búsqueda cancelada.|Search cancelled.|Recherche annulée.|Suche abgebrochen.
No hay actualizaciones disponibles.|No updates available.|Aucune mise à jour disponible.|Keine Updates verfügbar.
Actualizada correctamente|Updated successfully|Mise à jour réussie|Erfolgreich aktualisiert
 aplicación actualizada| app updated| application mise à jour| App aktualisiert
 aplicaciones actualizadas| apps updated| applications mises à jour| Apps aktualisiert
 fallida| failed| en échec| fehlgeschlagen
 fallidas| failed| en échec| fehlgeschlagen
 cancelada| cancelled| annulée| abgebrochen
 canceladas| cancelled| annulées| abgebrochen
 sin procesar (cancelado)| not processed (cancelled)| non traitées (annulé)| nicht verarbeitet (abgebrochen)
 sin procesar (detenido)| not processed (stopped)| non traitées (arrêté)| nicht verarbeitet (gestoppt)
Búsqueda de actualizaciones|Update search|Recherche de mises à jour|Suche nach Updates
Página actual|Current page|Page actuelle|Aktuelle Seite
Comando original del BAT|Original BAT command|Commande BAT d'origine|Ursprünglicher BAT-Befehl
Información|Information|Information|Information
COMANDO ORIGINAL DEL BAT|ORIGINAL BAT COMMAND|COMMANDE BAT D'ORIGINE|URSPRÜNGLICHER BAT-BEFEHL
Primavera|Spring|Printemps|Frühling
Rosa floral|Floral pink|Rose floral|Blütenrosa
Verano|Summer|Été|Sommer
Verde y menta|Green and mint|Vert et menthe|Grün und Minze
Otoño|Autumn|Automne|Herbst
Cobre y tonos tierra|Copper and earth tones|Cuivre et tons terre|Kupfer und Erdtöne
Invierno|Winter|Hiver|Winter
Azul hielo|Ice blue|Bleu glacier|Eisblau
Claro|Light|Clair|Hell
Oscuro|Dark|Sombre|Dunkel
Español|Spanish|Espagnol|Spanisch
Inglés|English|Anglais|Englisch
Francés|French|Français|Französisch
Alemán|German|Allemand|Deutsch
Reparar|Repair|Réparer|Reparatur
Updater|Updater|Mises à jour|Updates
Comprobador de archivos del sistema|System File Checker|Vérificateur des fichiers système|Systemdatei-Überprüfung
Examina los archivos protegidos de Windows y repara los dañados.|Scans protected Windows files and repairs damaged ones.|Analyse les fichiers protégés de Windows et répare ceux qui sont endommagés.|Prüft geschützte Windows-Dateien und repariert beschädigte.
Comprobando archivos del sistema...|Checking system files...|Vérification des fichiers système...|Systemdateien werden geprüft...
Comprueba si la imagen de Windows está marcada como dañada.|Checks whether the Windows image is flagged as damaged.|Vérifie si l'image de Windows est signalée comme endommagée.|Prüft, ob das Windows-Abbild als beschädigt markiert ist.
Comprobando Windows...|Checking Windows...|Vérification de Windows...|Windows wird geprüft...
Analiza a fondo el almacén de componentes en busca de daños.|Scans the component store thoroughly for damage.|Analyse en profondeur le magasin de composants à la recherche de dommages.|Durchsucht den Komponentenspeicher gründlich nach Schäden.
Analizando la imagen del sistema...|Analyzing the system image...|Analyse de l'image système...|Systemabbild wird analysiert...
Repara la imagen del sistema (puede usar Windows Update).|Repairs the system image (may use Windows Update).|Répare l'image système (peut utiliser Windows Update).|Repariert das Systemabbild (kann Windows Update verwenden).
Reparando imagen del sistema...|Repairing system image...|Réparation de l'image système...|Systemabbild wird repariert...
Detiene la actualización en curso inmediatamente y no procesa el resto de la cola.|Stops the running update immediately and skips the rest of the queue.|Arrête immédiatement la mise à jour en cours, sans traiter le reste de la file.|Stoppt das laufende Update sofort und verarbeitet den Rest der Warteschlange nicht.
Vuelve a buscar y actualiza una a una todas las aplicaciones no bloqueadas.|Searches again and updates every unblocked app one by one.|Relance la recherche et met à jour une par une toutes les applications non bloquées.|Sucht erneut und aktualisiert alle nicht gesperrten Apps nacheinander.
No se pueden buscar actualizaciones|Updates cannot be searched|Impossible de rechercher les mises à jour|Updates können nicht gesucht werden
Instala \"Instalador de aplicaciones\" desde Microsoft Store. Todas las apps, Limpieza y Reparar siguen funcionando con normalidad.|Install \"App Installer\" from the Microsoft Store. All apps, Cleanup and Repair keep working normally.|Installez \"Programme d'installation d'application\" depuis le Microsoft Store. Toutes les applis, Nettoyage et Réparer fonctionnent normalement.|Installiere \"App-Installer\" aus dem Microsoft Store. Alle Apps, Bereinigung und Reparatur funktionieren weiterhin normal.
No se pudieron consultar las actualizaciones|Updates could not be checked|Impossible de vérifier les mises à jour|Updates konnten nicht abgefragt werden
 aplicación instalada| app installed| application installée| App installiert
 aplicaciones instaladas| apps installed| applications installées| Apps installiert
 con actualización| with an update| avec mise à jour| mit Update
 con actualizaciones| with updates| avec mises à jour| mit Updates
 bloqueada| blocked| bloquée| gesperrt
 bloqueadas| blocked| bloquées| gesperrt
Gestiona las actualizaciones de tus aplicaciones.|Manage your app updates.|Gérez les mises à jour de vos applications.|Verwalte die Updates deiner Apps.
Con actualización|With update|Avec mise à jour|Mit Update
Todas las apps|All apps|Toutes les applis|Alle Apps
Actualizar|Update|Mettre à jour|Aktualisieren
Desbloquear|Unblock|Débloquer|Entsperren
Bloquear|Block|Bloquer|Sperren
Desinstalar|Uninstall|Désinstaller|Deinstallieren
Actualizar {0}|Update {0}|Mettre à jour {0}|{0} aktualisieren
Desinstalar {0}|Uninstall {0}|Désinstaller {0}|{0} deinstallieren
Desbloquear {0}|Unblock {0}|Débloquer {0}|{0} entsperren
Bloquear {0}|Block {0}|Bloquer {0}|{0} sperren
Leaf Core volverá a proponer sus actualizaciones.|Leaf Core will offer its updates again.|Leaf Core proposera à nouveau ses mises à jour.|Leaf Core schlägt seine Updates wieder vor.
La aplicación sigue en la lista, pero Leaf Core deja de proponer sus actualizaciones.|The app stays in the list, but Leaf Core stops offering its updates.|L'application reste dans la liste, mais Leaf Core ne propose plus ses mises à jour.|Die App bleibt in der Liste, aber Leaf Core schlägt keine Updates mehr dafür vor.
El identificador de este paquete no se pudo leer completo.\nPor seguridad no se actualizará automáticamente.|This package's ID could not be read in full.\nFor safety it will not be updated automatically.|L'identifiant de ce paquet n'a pas pu être lu en entier.\nPar sécurité, il ne sera pas mis à jour automatiquement.|Die ID dieses Pakets konnte nicht vollständig gelesen werden.\nAus Sicherheitsgründen wird es nicht automatisch aktualisiert.
Desinstalando|Uninstalling|Désinstallation|Wird deinstalliert
Bloqueada|Blocked|Bloquée|Gesperrt
Al día|Up to date|À jour|Aktuell
Versión instalada {0}, disponible {1}.|Installed version {0}, available {1}.|Version installée {0}, disponible {1}.|Installierte Version {0}, verfügbar {1}.
Versión instalada {0}.|Installed version {0}.|Version installée {0}.|Installierte Version {0}.
Fabricante {0}.|Publisher {0}.|Éditeur {0}.|Herausgeber {0}.
Bloqueada: Leaf Core no propone sus actualizaciones.|Blocked: Leaf Core does not offer its updates.|Bloquée : Leaf Core ne propose pas ses mises à jour.|Gesperrt: Leaf Core schlägt keine Updates dafür vor.
Desinstalando.|Uninstalling.|Désinstallation en cours.|Wird deinstalliert.
¿Desinstalar {0}?|Uninstall {0}?|Désinstaller {0} ?|{0} deinstallieren?
Se abrirá el desinstalador de la aplicación con su propio asistente. Sigue sus pasos para terminar. Leaf Core no borra archivos ni claves del Registro por su cuenta.|The app's uninstaller will open with its own wizard. Follow its steps to finish. Leaf Core does not delete files or Registry keys on its own.|Le programme de désinstallation de l'application s'ouvrira avec son propre assistant. Suivez ses étapes pour terminer. Leaf Core ne supprime ni fichiers ni clés du Registre de lui-même.|Das Deinstallationsprogramm der App öffnet sich mit seinem eigenen Assistenten. Folge seinen Schritten. Leaf Core löscht selbst keine Dateien oder Registrierungsschlüssel.
Desinstalador abierto: sigue sus pasos para terminar.|Uninstaller open: follow its steps to finish.|Programme de désinstallation ouvert : suivez ses étapes.|Deinstallationsprogramm geöffnet: Folge seinen Schritten.
Abriendo el desinstalador de {0}|Opening the uninstaller for {0}|Ouverture du programme de désinstallation de {0}|Deinstallationsprogramm von {0} wird geöffnet
{0} se ha desinstalado.|{0} was uninstalled.|{0} a été désinstallé.|{0} wurde deinstalliert.
No se pudo abrir el desinstalador de {0} (error {1}).|The uninstaller for {0} could not be opened (error {1}).|Impossible d'ouvrir le programme de désinstallation de {0} (erreur {1}).|Das Deinstallationsprogramm von {0} konnte nicht geöffnet werden (Fehler {1}).
Desinstalación de {0} cancelada: la aplicación sigue instalada.|Uninstall of {0} cancelled: the app is still installed.|Désinstallation de {0} annulée : l'application est toujours installée.|Deinstallation von {0} abgebrochen: Die App ist weiterhin installiert.
El desinstalador de {0} terminó con el código {1}: la aplicación sigue instalada.|The uninstaller for {0} ended with code {1}: the app is still installed.|Le programme de désinstallation de {0} s'est terminé avec le code {1} : l'application est toujours installée.|Das Deinstallationsprogramm von {0} endete mit Code {1}: Die App ist weiterhin installiert.
{0} sigue instalada. Si el desinstalador sigue abierto, termina sus pasos y pulsa Buscar de nuevo.|{0} is still installed. If the uninstaller is still open, finish its steps and press Search again.|{0} est toujours installé. Si le programme de désinstallation est encore ouvert, terminez ses étapes et appuyez sur Rechercher à nouveau.|{0} ist weiterhin installiert. Ist das Deinstallationsprogramm noch offen, schließe es ab und drücke Erneut suchen.
No se pudo guardar la lista de bloqueos en %LOCALAPPDATA%\\LeafCore. No se ha cambiado nada.|The block list could not be saved in %LOCALAPPDATA%\\LeafCore. Nothing was changed.|Impossible d'enregistrer la liste de blocage dans %LOCALAPPDATA%\\LeafCore. Rien n'a été modifié.|Die Sperrliste konnte nicht in %LOCALAPPDATA%\\LeafCore gespeichert werden. Es wurde nichts geändert.
La búsqueda no respondió en 5 minutos y se ha detenido. Prueba a buscar de nuevo.|The search did not respond within 5 minutes and was stopped. Try searching again.|La recherche n'a pas répondu en 5 minutes et a été arrêtée. Relancez la recherche.|Die Suche hat 5 Minuten lang nicht reagiert und wurde gestoppt. Versuche es erneut.
No se pudo iniciar la búsqueda (error {0}).|The search could not start (error {0}).|Impossible de lancer la recherche (erreur {0}).|Die Suche konnte nicht starten (Fehler {0}).
No hay actualizaciones permitidas: todas las aplicaciones con actualización están bloqueadas o sin información suficiente.|No allowed updates: every app with an update is blocked or lacks information.|Aucune mise à jour autorisée : toutes les applications concernées sont bloquées ou sans informations suffisantes.|Keine erlaubten Updates: Alle Apps mit Update sind gesperrt oder haben zu wenige Informationen.
Cancelada: la actualización y su instalador se han detenido|Cancelled: the update and its installer were stopped|Annulée : la mise à jour et son programme d'installation ont été arrêtés|Abgebrochen: Update und Installer wurden gestoppt
Sin respuesta en 30 minutos: la actualización se ha detenido|No response in 30 minutes: the update was stopped|Aucune réponse en 30 minutes : la mise à jour a été arrêtée|Keine Antwort in 30 Minuten: Das Update wurde gestoppt
No se pudo iniciar la actualización (error {0})|The update could not start (error {0})|Impossible de lancer la mise à jour (erreur {0})|Das Update konnte nicht starten (Fehler {0})
Desinstalación de una aplicación|App uninstall|Désinstallation d'une application|Deinstallation einer App
Actualización de aplicaciones|App updates|Mise à jour des applications|App-Updates
Monitor|Monitor|Moniteur|Monitor
Aplicaciones|Apps|Applications|Apps
Actualizar lista|Refresh list|Actualiser la liste|Liste aktualisieren
Todas|All|Toutes|Alle
Escritorio|Desktop|Bureau|Desktop
Microsoft Store|Microsoft Store|Microsoft Store|Microsoft Store
Para revisar|To review|À vérifier|Zu prüfen
Buscar por nombre o fabricante|Search by name or publisher|Rechercher par nom ou éditeur|Nach Name oder Herausgeber suchen
Buscar aplicaciones|Search apps|Rechercher des applications|Apps suchen
Nombre|Name|Nom|Name
Fabricante|Publisher|Éditeur|Herausgeber
Fecha|Date|Date|Datum
Tamaño|Size|Taille|Größe
Ordenar por|Sort by|Trier par|Sortieren nach
Orden descendente|Descending order|Ordre décroissant|Absteigend
Orden ascendente|Ascending order|Ordre croissant|Aufsteigend
Midiendo carpetas...|Measuring folders...|Mesure des dossiers...|Ordner werden gemessen...
Leyendo las aplicaciones instaladas...|Reading installed apps...|Lecture des applications installées...|Installierte Apps werden gelesen...
{0} en disco|{0} on disk|{0} sur le disque|{0} auf dem Datenträger
 para revisar| to review| à vérifier| zu prüfen
{0} mostradas|{0} shown|{0} affichées|{0} angezeigt
No se encontraron aplicaciones|No apps found|Aucune application trouvée|Keine Apps gefunden
Ninguna aplicación coincide|No app matches|Aucune application ne correspond|Keine App passt
Windows no ha devuelto ninguna aplicación instalada.|Windows returned no installed apps.|Windows n'a renvoyé aucune application installée.|Windows hat keine installierten Apps zurückgegeben.
Prueba con otra búsqueda u otro filtro.|Try another search or filter.|Essayez une autre recherche ou un autre filtre.|Versuche eine andere Suche oder einen anderen Filter.
Instalada el {0}.|Installed on {0}.|Installée le {0}.|Installiert am {0}.
Tamaño {0}.|Size {0}.|Taille {0}.|Größe {0}.
Ubicación {0}.|Location {0}.|Emplacement {0}.|Speicherort {0}.
Aplicación de Microsoft Store.|Microsoft Store app.|Application du Microsoft Store.|Microsoft Store-App.
Para revisar: {0}|To review: {0}|À vérifier : {0}|Zu prüfen: {0}
Configuración|Settings|Paramètres|Einstellungen
Ubicación|Location|Emplacement|Speicherort
Abrir la ubicación de {0}|Open the location of {0}|Ouvrir l'emplacement de {0}|Speicherort von {0} öffnen
Abrir Configuración para desinstalar {0}|Open Settings to uninstall {0}|Ouvrir les Paramètres pour désinstaller {0}|Einstellungen öffnen, um {0} zu deinstallieren
Windows no tiene registrada la carpeta de esta aplicación.|Windows has no folder recorded for this app.|Windows n'a aucun dossier enregistré pour cette application.|Windows hat für diese App keinen Ordner gespeichert.
Las aplicaciones de Microsoft Store se desinstalan desde Configuración de Windows.|Microsoft Store apps are uninstalled from Windows Settings.|Les applications du Microsoft Store se désinstallent depuis les Paramètres de Windows.|Microsoft Store-Apps werden in den Windows-Einstellungen deinstalliert.
La carpeta registrada para esta aplicación ya no existe.|The folder recorded for this app no longer exists.|Le dossier enregistré pour cette application n'existe plus.|Der für diese App gespeicherte Ordner existiert nicht mehr.
Sistema|System|Système|System
Store|Store|Store|Store
Es una aplicación de Microsoft Store. Se abrirá Configuración de Windows > Aplicaciones: búscala allí y pulsa Desinstalar. Leaf Core no la elimina por su cuenta.|This is a Microsoft Store app. Windows Settings > Apps will open: find it there and press Uninstall. Leaf Core does not remove it on its own.|C'est une application du Microsoft Store. Les Paramètres de Windows > Applications vont s'ouvrir : recherchez-la et appuyez sur Désinstaller. Leaf Core ne la supprime pas lui-même.|Dies ist eine Microsoft Store-App. Windows-Einstellungen > Apps wird geöffnet: Suche sie dort und drücke Deinstallieren. Leaf Core entfernt sie nicht selbst.
Abrir Configuración|Open Settings|Ouvrir les Paramètres|Einstellungen öffnen
No se pudo abrir Configuración de Windows.|Could not open Windows Settings.|Impossible d'ouvrir les Paramètres de Windows.|Die Windows-Einstellungen konnten nicht geöffnet werden.
Configuración abierta: busca {0} y pulsa Desinstalar. Después pulsa Actualizar lista.|Settings opened: find {0} and press Uninstall. Then press Refresh list.|Paramètres ouverts : recherchez {0} et appuyez sur Désinstaller. Appuyez ensuite sur Actualiser la liste.|Einstellungen geöffnet: Suche {0} und drücke Deinstallieren. Drücke danach Liste aktualisieren.
Ya hay un desinstalador abierto. Termina ese primero.|An uninstaller is already open. Finish that one first.|Un programme de désinstallation est déjà ouvert. Terminez-le d'abord.|Ein Deinstallationsprogramm ist bereits geöffnet. Schließe es zuerst ab.
{0} sigue instalada. Si el desinstalador sigue abierto, termina sus pasos y pulsa Actualizar lista.|{0} is still installed. If the uninstaller is still open, finish its steps and press Refresh list.|{0} est toujours installée. Si le programme de désinstallation est encore ouvert, terminez ses étapes et appuyez sur Actualiser la liste.|{0} ist noch installiert. Wenn das Deinstallationsprogramm noch geöffnet ist, schließe seine Schritte ab und drücke Liste aktualisieren.
Borrar búsqueda|Clear search|Effacer la recherche|Suche löschen
El desinstalador registrado ya no existe: puede ser una entrada que quedó tras borrar la aplicación.|The recorded uninstaller no longer exists: this may be an entry left behind after the app was deleted.|Le programme de désinstallation enregistré n'existe plus : il peut s'agir d'une entrée restée après la suppression de l'application.|Das gespeicherte Deinstallationsprogramm existiert nicht mehr: Möglicherweise ein Eintrag, der nach dem Löschen der App übrig blieb.
La carpeta de instalación registrada ya no existe.|The recorded install folder no longer exists.|Le dossier d'installation enregistré n'existe plus.|Der gespeicherte Installationsordner existiert nicht mehr.
Software promocional o de prueba que suele venir preinstalado.|Promotional or trial software that often comes preinstalled.|Logiciel promotionnel ou d'essai souvent préinstallé.|Werbe- oder Testsoftware, die oft vorinstalliert ist.
Hay otra versión de esta aplicación instalada.|Another version of this app is installed.|Une autre version de cette application est installée.|Eine andere Version dieser App ist installiert.
Componente de Windows: Leaf Core no lo desinstala.|Windows component: Leaf Core does not uninstall it.|Composant de Windows : Leaf Core ne le désinstalle pas.|Windows-Komponente: Leaf Core deinstalliert sie nicht.
La aplicación no tiene un desinstalador registrado.|The app has no registered uninstaller.|L'application n'a pas de programme de désinstallation enregistré.|Die App hat kein registriertes Deinstallationsprogramm.
No figura en la lista de aplicaciones instaladas de Windows: no se puede desinstalar desde aquí.|It is not in Windows' list of installed apps: it cannot be uninstalled from here.|Elle ne figure pas dans la liste des applications installées de Windows : impossible de la désinstaller d'ici.|Sie steht nicht in der Windows-Liste installierter Apps: Sie kann hier nicht deinstalliert werden.
Leyendo los programas de inicio...|Reading startup programs...|Lecture des programmes de démarrage...|Autostartprogramme werden gelesen...
{0} programas de inicio  \x00B7  {1} activados|{0} startup programs  \x00B7  {1} enabled|{0} programmes de démarrage  \x00B7  {1} activés|{0} Autostartprogramme  \x00B7  {1} aktiviert
{0} para revisar|{0} to review|{0} à vérifier|{0} zu prüfen
Todos|All|Tous|Alle
Activados|Enabled|Activés|Aktiviert
Desactivados|Disabled|Désactivés|Deaktiviert
Buscar por nombre, fabricante o comando|Search by name, publisher or command|Rechercher par nom, éditeur ou commande|Nach Name, Herausgeber oder Befehl suchen
Buscar programas de inicio|Search startup programs|Rechercher des programmes de démarrage|Autostartprogramme suchen
Ningún programa se inicia con Windows|No program starts with Windows|Aucun programme ne démarre avec Windows|Kein Programm startet mit Windows
Ningún programa coincide|No program matches|Aucun programme ne correspond|Kein Programm passt
Origen: {0}.|Source: {0}.|Origine : {0}.|Quelle: {0}.
Firmado digitalmente.|Digitally signed.|Signé numériquement.|Digital signiert.
Sin firma digital.|No digital signature.|Sans signature numérique.|Keine digitale Signatur.
Impacto en el arranque: {0}.|Startup impact: {0}.|Impact au démarrage : {0}.|Auswirkung auf den Start: {0}.
Comando: {0}|Command: {0}|Commande : {0}|Befehl: {0}
Desactivar|Disable|Désactiver|Deaktivieren
Activar|Enable|Activer|Aktivieren
Desactivar {0}|Disable {0}|Désactiver {0}|{0} deaktivieren
Activar {0}|Enable {0}|Activer {0}|{0} aktivieren
Las entradas de una sola vez se ejecutan en el próximo inicio y se borran solas: no se pueden desactivar.|Run-once entries run at the next startup and remove themselves: they cannot be disabled.|Les entrées à exécution unique s'exécutent au prochain démarrage puis s'effacent : impossible de les désactiver.|Einmal-Einträge laufen beim nächsten Start und entfernen sich selbst: Sie können nicht deaktiviert werden.
Fabricante desconocido|Unknown publisher|Éditeur inconnu|Unbekannter Herausgeber
Impacto|Impact|Impact|Auswirkung
Windows midió un retraso de hasta {0} ms en el arranque por este programa.|Windows measured a startup delay of up to {0} ms caused by this program.|Windows a mesuré un retard au démarrage allant jusqu'à {0} ms dû à ce programme.|Windows hat eine Startverzögerung von bis zu {0} ms durch dieses Programm gemessen.
Aplicando|Applying|Application|Wird angewendet
Activado|Enabled|Activé|Aktiviert
Desactivado|Disabled|Désactivé|Deaktiviert
¿Desactivar {0} al iniciar Windows?|Disable {0} at Windows startup?|Désactiver {0} au démarrage de Windows ?|{0} beim Windows-Start deaktivieren?
El programa dejará de abrirse al iniciar sesión. No se borra nada: puedes volver a activarlo aquí o en el Administrador de tareas.|The program will stop opening when you sign in. Nothing is deleted: you can enable it again here or in Task Manager.|Le programme ne s'ouvrira plus à l'ouverture de session. Rien n'est supprimé : vous pouvez le réactiver ici ou dans le Gestionnaire des tâches.|Das Programm wird bei der Anmeldung nicht mehr geöffnet. Es wird nichts gelöscht: Du kannst es hier oder im Task-Manager wieder aktivieren.
Atención: es de Microsoft o de un fabricante de controladores o seguridad. Desactivarlo puede afectar al sonido, el panel táctil, la protección u otras funciones.|Caution: it comes from Microsoft or from a driver or security vendor. Disabling it may affect sound, the touchpad, protection or other features.|Attention : il provient de Microsoft ou d'un fabricant de pilotes ou de sécurité. Le désactiver peut affecter le son, le pavé tactile, la protection ou d'autres fonctions.|Achtung: Es stammt von Microsoft oder einem Treiber- bzw. Sicherheitshersteller. Das Deaktivieren kann Ton, Touchpad, Schutz oder andere Funktionen beeinträchtigen.
Este cambio necesita permisos de administrador. Reinicia Leaf Core como administrador desde Limpieza o Reparar.|This change needs administrator rights. Restart Leaf Core as administrator from Cleanup or Repair.|Cette modification nécessite des droits d'administrateur. Redémarrez Leaf Core en tant qu'administrateur depuis Nettoyage ou Réparer.|Diese Änderung erfordert Administratorrechte. Starte Leaf Core über Bereinigung oder Reparatur als Administrator neu.
No se pudo cambiar {0} (error {1}). No se ha modificado nada.|Could not change {0} (error {1}). Nothing was modified.|Impossible de modifier {0} (erreur {1}). Rien n'a été modifié.|{0} konnte nicht geändert werden (Fehler {1}). Es wurde nichts geändert.
{0} se abrirá al iniciar Windows.|{0} will open when Windows starts.|{0} s'ouvrira au démarrage de Windows.|{0} wird beim Windows-Start geöffnet.
{0} ya no se abrirá al iniciar Windows.|{0} will no longer open when Windows starts.|{0} ne s'ouvrira plus au démarrage de Windows.|{0} wird beim Windows-Start nicht mehr geöffnet.
Cambio en el inicio de Windows|Change to Windows startup|Modification du démarrage de Windows|Änderung am Windows-Start
Registro (usuario)|Registry (user)|Registre (utilisateur)|Registrierung (Benutzer)
Registro (todos los usuarios)|Registry (all users)|Registre (tous les utilisateurs)|Registrierung (alle Benutzer)
Registro (una sola vez)|Registry (run once)|Registre (une seule fois)|Registrierung (einmalig)
Carpeta Inicio (usuario)|Startup folder (user)|Dossier Démarrage (utilisateur)|Autostart-Ordner (Benutzer)
Carpeta Inicio (todos los usuarios)|Startup folder (all users)|Dossier Démarrage (tous les utilisateurs)|Autostart-Ordner (alle Benutzer)
Tarea programada|Scheduled task|Tâche planifiée|Geplante Aufgabe
Alto|High|Élevé|Hoch
Medio|Medium|Moyen|Mittel
Bajo|Low|Faible|Niedrig
Sin datos|No data|Aucune donnée|Keine Daten
No se pudo determinar qué programa ejecuta.|Could not determine which program it runs.|Impossible de déterminer quel programme il exécute.|Es konnte nicht ermittelt werden, welches Programm ausgeführt wird.
El programa que ejecuta ya no existe.|The program it runs no longer exists.|Le programme exécuté n'existe plus.|Das ausgeführte Programm existiert nicht mehr.
Se ejecuta desde una carpeta temporal.|It runs from a temporary folder.|Il s'exécute depuis un dossier temporaire.|Es wird aus einem temporären Ordner ausgeführt.
Programa sin firma digital en una carpeta de datos de usuario.|Unsigned program in a user data folder.|Programme sans signature numérique dans un dossier de données utilisateur.|Programm ohne digitale Signatur in einem Benutzerdatenordner.
El mismo programa se inicia desde más de una entrada.|The same program starts from more than one entry.|Le même programme démarre depuis plusieurs entrées.|Dasselbe Programm startet über mehr als einen Eintrag.
Monitor del sistema|System monitor|Moniteur système|Systemmonitor
Inicio de Windows|Windows startup|Démarrage de Windows|Windows-Start
Leyendo los datos del sistema...|Reading system data...|Lecture des données système...|Systemdaten werden gelesen...
{0} procesos  \x00B7  se actualiza cada segundo mientras esta vista está abierta|{0} processes  \x00B7  updates every second while this view is open|{0} processus  \x00B7  mise à jour chaque seconde tant que cette vue est ouverte|{0} Prozesse  \x00B7  wird jede Sekunde aktualisiert, solange diese Ansicht geöffnet ist
No disponible|Not available|Non disponible|Nicht verfügbar
{0} procesadores lógicos|{0} logical processors|{0} processeurs logiques|{0} logische Prozessoren
Temperatura: {0}|Temperature: {0}|Température : {0}|Temperatur: {0}
Windows no ofrece una forma segura de leer la temperatura de la CPU sin instalar un controlador de bajo nivel: Leaf Core no lo hace.|Windows offers no safe way to read the CPU temperature without installing a low-level driver: Leaf Core does not do that.|Windows n'offre aucun moyen sûr de lire la température du processeur sans installer un pilote de bas niveau : Leaf Core ne le fait pas.|Windows bietet keine sichere Möglichkeit, die CPU-Temperatur ohne einen Low-Level-Treiber zu lesen: Leaf Core installiert keinen.
{0} de {1} en uso|{0} of {1} in use|{0} sur {1} utilisés|{0} von {1} belegt
Confirmada: {0} de {1}|Committed: {0} of {1}|Validée : {0} sur {1}|Zugesichert: {0} von {1}
Memoria de vídeo: {0} de {1}|Video memory: {0} of {1}|Mémoire vidéo : {0} sur {1}|Videospeicher: {0} von {1}
Lectura: {0}|Read: {0}|Lecture : {0}|Lesen: {0}
Escritura: {0}|Write: {0}|Écriture : {0}|Schreiben: {0}
Disco {0}: {1} activo|Disk {0}: {1} active|Disque {0} : {1} actif|Datenträger {0}: {1} aktiv
Ordenar procesos por {0}|Sort processes by {0}|Trier les processus par {0}|Prozesse nach {0} sortieren
E/S incluye lecturas y escrituras de disco, red y dispositivos. Memoria es la memoria privada del proceso.|I/O includes disk, network and device reads and writes. Memory is the process's private memory.|E/S inclut les lectures et écritures disque, réseau et périphériques. Mémoire est la mémoire privée du processus.|E/A umfasst Lese- und Schreibvorgänge auf Datenträger, Netzwerk und Geräten. Speicher ist der private Speicher des Prozesses.
{0}: CPU {1}, memoria {2}|{0}: CPU {1}, memory {2}|{0} : processeur {1}, mémoire {2}|{0}: CPU {1}, Speicher {2}
CPU|CPU|Processeur|CPU
Memoria|Memory|Mémoire|Arbeitsspeicher
GPU|GPU|GPU|GPU
Disco|Disk|Disque|Datenträger
Proceso|Process|Processus|Prozess
E/S|I/O|E/S|E/A
Apariencia, idioma y actualizaciones de Leaf Core|Leaf Core appearance, language and updates|Apparence, langue et mises à jour de Leaf Core|Darstellung, Sprache und Updates von Leaf Core
No se pudo conectar con GitHub. Comprueba tu conexión a Internet e inténtalo de nuevo.|Could not connect to GitHub. Check your Internet connection and try again.|Impossible de se connecter à GitHub. Vérifiez votre connexion Internet et réessayez.|Keine Verbindung zu GitHub. Prüfe deine Internetverbindung und versuche es erneut.
GitHub ha limitado las consultas desde tu conexión. Inténtalo de nuevo dentro de una hora.|GitHub has limited requests from your connection. Try again in an hour.|GitHub a limité les requêtes depuis votre connexion. Réessayez dans une heure.|GitHub hat die Anfragen von deiner Verbindung begrenzt. Versuche es in einer Stunde erneut.
La información de la actualización no es válida. No se ha instalado nada.|The update information is not valid. Nothing was installed.|Les informations de mise à jour ne sont pas valides. Rien n'a été installé.|Die Update-Informationen sind ungültig. Es wurde nichts installiert.
La descarga no coincide con la publicada (SHA-256). Se ha descartado y no se ha instalado nada.|The download does not match the published file (SHA-256). It was discarded and nothing was installed.|Le téléchargement ne correspond pas au fichier publié (SHA-256). Il a été supprimé et rien n'a été installé.|Der Download stimmt nicht mit der veröffentlichten Datei überein (SHA-256). Er wurde verworfen und nichts wurde installiert.
No se pudieron escribir los archivos. Comprueba el espacio libre del disco.|The files could not be written. Check the free disk space.|Impossible d'écrire les fichiers. Vérifiez l'espace disque libre.|Die Dateien konnten nicht geschrieben werden. Prüfe den freien Speicherplatz.
Windows no dio permiso para actualizar la carpeta de Leaf Core. Sigue la versión que tenías.|Windows did not allow updating the Leaf Core folder. You still have your current version.|Windows n'a pas autorisé la mise à jour du dossier de Leaf Core. Vous conservez votre version actuelle.|Windows hat die Aktualisierung des Leaf-Core-Ordners nicht erlaubt. Deine bisherige Version bleibt erhalten.
Leaf Core está abierto en otra ventana. Ciérrala e inténtalo de nuevo.|Leaf Core is open in another window. Close it and try again.|Leaf Core est ouvert dans une autre fenêtre. Fermez-la et réessayez.|Leaf Core ist in einem anderen Fenster geöffnet. Schließe es und versuche es erneut.
La versión nueva no pudo iniciarse. Se mantiene la versión anterior con tus preferencias.|The new version could not start. The previous version was kept, with your preferences.|La nouvelle version n'a pas pu démarrer. La version précédente est conservée, avec vos préférences.|Die neue Version konnte nicht starten. Die vorherige Version bleibt mit deinen Einstellungen erhalten.
Ya hay otra actualización de Leaf Core en curso.|Another Leaf Core update is already in progress.|Une autre mise à jour de Leaf Core est déjà en cours.|Ein anderes Leaf-Core-Update läuft bereits.
No se pudo completar la actualización.|The update could not be completed.|La mise à jour n'a pas pu être terminée.|Das Update konnte nicht abgeschlossen werden.
Instalando la actualización. Leaf Core se cerrará y se volverá a abrir.|Installing the update. Leaf Core will close and open again.|Installation de la mise à jour. Leaf Core va se fermer puis se rouvrir.|Das Update wird installiert. Leaf Core wird geschlossen und wieder geöffnet.
Descargando la actualización|Downloading the update|Téléchargement de la mise à jour|Update wird heruntergeladen
Leaf Core {0} instalado|Leaf Core {0} installed|Leaf Core {0} installé|Leaf Core {0} installiert
Leaf Core está actualizado|Leaf Core is up to date|Leaf Core est à jour|Leaf Core ist aktuell
Hay una versión nueva de Leaf Core: {0}|A new version of Leaf Core is available: {0}|Une nouvelle version de Leaf Core est disponible : {0}|Eine neue Version von Leaf Core ist verfügbar: {0}
Nueva versión de Leaf Core|New version of Leaf Core|Nouvelle version de Leaf Core|Neue Version von Leaf Core
Actualización lista|Update ready|Mise à jour prête|Update bereit
Instalando la actualización|Installing the update|Installation de la mise à jour|Update wird installiert
Actualización completada|Update completed|Mise à jour terminée|Update abgeschlossen
No se pudo actualizar|Could not update|Échec de la mise à jour|Update fehlgeschlagen
Leaf Core ha pasado de {0} a {1}|Leaf Core went from {0} to {1}|Leaf Core est passé de {0} à {1}|Leaf Core wurde von {0} auf {1} aktualisiert
Instalada: {0}  \x2192  Disponible: {1}|Installed: {0}  \x2192  Available: {1}|Installée : {0}  \x2192  Disponible : {1}|Installiert: {0}  \x2192  Verfügbar: {1}
Versión instalada: {0}|Installed version: {0}|Version installée : {0}|Installierte Version: {0}
Novedades|What's new|Nouveautés|Neuerungen
{0} % de {1}|{0}% of {1}|{0} % sur {1}|{0} % von {1}
Se instalará cuando termine la operación en curso.|It will be installed when the current operation finishes.|Elle sera installée à la fin de l'opération en cours.|Es wird installiert, sobald der laufende Vorgang beendet ist.
Leaf Core se cerrará y se volverá a abrir en unos segundos.|Leaf Core will close and open again in a few seconds.|Leaf Core va se fermer puis se rouvrir dans quelques secondes.|Leaf Core wird in wenigen Sekunden geschlossen und wieder geöffnet.
Recordar más tarde|Remind me later|Me le rappeler plus tard|Später erinnern
Actualizar ahora|Update now|Mettre à jour|Jetzt aktualisieren
Entendido|Got it|Compris|Verstanden
Reintentar|Try again|Réessayer|Erneut versuchen
Versión disponible: {0}|Available version: {0}|Version disponible : {0}|Verfügbare Version: {0}
Leaf Core busca versiones nuevas al abrirse y cada seis horas.|Leaf Core looks for new versions when it opens and every six hours.|Leaf Core recherche les nouvelles versions à l'ouverture et toutes les six heures.|Leaf Core sucht beim Öffnen und alle sechs Stunden nach neuen Versionen.
Buscar actualizaciones|Check for updates|Rechercher des mises à jour|Nach Updates suchen
Volver a la versión {0}|Go back to version {0}|Revenir à la version {0}|Zur Version {0} zurückkehren
Las actualizaciones se descargan de GitHub, se comprueban con SHA-256 y conservan tus preferencias.|Updates are downloaded from GitHub, checked with SHA-256 and keep your preferences.|Les mises à jour sont téléchargées depuis GitHub, vérifiées avec SHA-256 et conservent vos préférences.|Updates werden von GitHub geladen, mit SHA-256 geprüft und behalten deine Einstellungen bei.
Leaf Core es software libre (licencia MIT), desarrollado con asistencia de inteligencia artificial. Código, licencias y créditos: {0}|Leaf Core is free software (MIT license), developed with artificial intelligence assistance. Code, licenses and credits: {0}|Leaf Core est un logiciel libre (licence MIT), développé avec l'aide de l'intelligence artificielle. Code, licences et crédits : {0}|Leaf Core ist freie Software (MIT-Lizenz), entwickelt mit Unterstützung künstlicher Intelligenz. Code, Lizenzen und Danksagungen: {0}
Sin problemas|No issues|Aucun problème|Keine Probleme
Windows ha denegado el cambio. Puede que lo proteja el antivirus o tu organización.|Windows denied the change. Your antivirus or your organization may be protecting it.|Windows a refusé la modification. Votre antivirus ou votre organisation la protège peut-être.|Windows hat die Änderung verweigert. Möglicherweise schützt sie dein Virenschutz oder deine Organisation.
No se pudo completar (error {0}).|Could not be completed (error {0}).|Opération impossible (erreur {0}).|Konnte nicht abgeschlossen werden (Fehler {0}).
No había nada que cambiar: ya estaba correcto.|Nothing to change: it was already correct.|Rien à modifier : tout était déjà correct.|Nichts zu ändern: Es war bereits in Ordnung.
Hay una actualización esperando un reinicio. Reinicia Windows y vuelve a probar.|An update is waiting for a restart. Restart Windows and try again.|Une mise à jour attend un redémarrage. Redémarrez Windows et réessayez.|Ein Update wartet auf einen Neustart. Starte Windows neu und versuche es noch einmal.
Deteniendo Windows Update...|Stopping Windows Update...|Arrêt de Windows Update...|Windows Update wird angehalten...
Apartando las carpetas de Windows Update...|Setting the Windows Update folders aside...|Mise de côté des dossiers de Windows Update...|Windows-Update-Ordner werden beiseitegelegt...
Iniciando Windows Update...|Starting Windows Update...|Démarrage de Windows Update...|Windows Update wird gestartet...
Windows Update se ha restablecido, pero el catálogo de firmas estaba en uso. Si el error continúa, reinicia y repite.|Windows Update was reset, but the signature catalog was in use. If the error continues, restart and repeat.|Windows Update a été réinitialisé, mais le catalogue de signatures était utilisé. Si l'erreur persiste, redémarrez et recommencez.|Windows Update wurde zurückgesetzt, aber der Signaturkatalog war in Verwendung. Falls der Fehler bleibt, starte neu und wiederhole es.
Windows Update se ha restablecido. Busca actualizaciones de nuevo.|Windows Update was reset. Check for updates again.|Windows Update a été réinitialisé. Recherchez à nouveau des mises à jour.|Windows Update wurde zurückgesetzt. Suche erneut nach Updates.
Se ha restaurado la configuración anterior.|The previous settings were restored.|La configuration précédente a été restaurée.|Die vorherigen Einstellungen wurden wiederhergestellt.
Aplicando el arreglo...|Applying the fix...|Application de la correction...|Korrektur wird angewendet...
Arreglo aplicado.|Fix applied.|Correction appliquée.|Korrektur angewendet.
Arreglo aplicado. Cierra sesión y vuelve a entrar.|Fix applied. Sign out and sign in again.|Correction appliquée. Fermez la session puis rouvrez-la.|Korrektur angewendet. Melde dich ab und wieder an.
Arreglo aplicado. Reinicia Windows para terminar.|Fix applied. Restart Windows to finish.|Correction appliquée. Redémarrez Windows pour terminer.|Korrektur angewendet. Starte Windows neu, um sie abzuschließen.
Vaciando la caché de la Store...|Clearing the Store cache...|Vidage du cache du Store...|Store-Cache wird geleert...
Registrando los componentes...|Registering the components...|Enregistrement des composants...|Komponenten werden registriert...
Reiniciando el Explorador...|Restarting Explorer...|Redémarrage de l'Explorateur...|Explorer wird neu gestartet...
Hecho, pero una parte no se pudo completar (código {0}).|Done, but one part could not be completed (code {0}).|Terminé, mais une partie n'a pas pu être effectuée (code {0}).|Fertig, aber ein Teil konnte nicht abgeschlossen werden (Code {0}).
Caché vaciada en parte: otro programa usaba algunos archivos. Reinicia y repite si sigue igual.|Cache partly cleared: another program was using some files. Restart and repeat if nothing changes.|Cache vidé en partie : un autre programme utilisait certains fichiers. Redémarrez et recommencez si rien ne change.|Cache teilweise geleert: Ein anderes Programm verwendete einige Dateien. Starte neu und wiederhole es, falls es so bleibt.
No se pudo guardar la copia previa, así que no se ha cambiado nada.|The backup copy could not be saved, so nothing was changed.|La copie préalable n'a pas pu être enregistrée : rien n'a été modifié.|Die Sicherungskopie konnte nicht gespeichert werden, daher wurde nichts geändert.
Windows no pudo restablecer alguna parte. Reinicia y comprueba la conexión.|Windows could not reset some part. Restart and check the connection.|Windows n'a pas pu réinitialiser une partie. Redémarrez et vérifiez la connexion.|Windows konnte einen Teil nicht zurücksetzen. Starte neu und prüfe die Verbindung.
Actualizando las definiciones de Defender...|Updating the Defender definitions...|Mise à jour des définitions de Defender...|Defender-Definitionen werden aktualisiert...
Bloqueos quitados, pero no se pudieron actualizar las definiciones. Reinicia y ábrelo desde Seguridad de Windows.|Blocks removed, but the definitions could not be updated. Restart and open it from Windows Security.|Blocages supprimés, mais les définitions n'ont pas pu être mises à jour. Redémarrez et ouvrez-le depuis Sécurité Windows.|Sperren entfernt, aber die Definitionen konnten nicht aktualisiert werden. Starte neu und öffne ihn über Windows-Sicherheit.
Defender no estaba bloqueado. Sus definiciones están al día.|Defender was not blocked. Its definitions are up to date.|Defender n'était pas bloqué. Ses définitions sont à jour.|Defender war nicht gesperrt. Seine Definitionen sind aktuell.
El servicio de búsqueda está desactivado en este equipo.|The search service is disabled on this PC.|Le service de recherche est désactivé sur cet ordinateur.|Der Suchdienst ist auf diesem PC deaktiviert.
Windows está creando el índice de nuevo. Puede tardar un rato.|Windows is building the index again. It may take a while.|Windows recrée l'index. Cela peut prendre un moment.|Windows erstellt den Index neu. Das kann eine Weile dauern.
El menú Inicio o la búsqueda no responden|Start menu or search not responding|Le menu Démarrer ou la recherche ne répond pas|Startmenü oder Suche reagiert nicht
Inicio, la barra de tareas o el panel de notificaciones no se abren o se cierran solos.|Start, the taskbar or the notification panel do not open or close by themselves.|Démarrer, la barre des tâches ou le panneau de notifications ne s'ouvrent pas ou se ferment seuls.|Start, Taskleiste oder Benachrichtigungsbereich öffnen sich nicht oder schließen sich von selbst.
Vuelve a registrar los componentes de Inicio de Windows. No borra aplicaciones ni accesos anclados.|Registers the Windows Start components again. It does not delete apps or pinned items.|Réenregistre les composants du menu Démarrer. Ne supprime ni applications ni éléments épinglés.|Registriert die Windows-Startkomponenten neu. Apps und angeheftete Elemente bleiben erhalten.
Iconos o miniaturas estropeados|Broken icons or thumbnails|Icônes ou miniatures abîmées|Fehlerhafte Symbole oder Miniaturen
Iconos en blanco o equivocados y miniaturas que no corresponden al archivo.|Blank or wrong icons, and thumbnails that do not match the file.|Icônes vides ou erronées et miniatures qui ne correspondent pas au fichier.|Leere oder falsche Symbole und Miniaturen, die nicht zur Datei passen.
Borra la caché de iconos y miniaturas. Windows la crea de nuevo; tus archivos no se tocan.|Deletes the icon and thumbnail cache. Windows creates it again; your files are not touched.|Supprime le cache des icônes et des miniatures. Windows le recrée ; vos fichiers ne sont pas touchés.|Löscht den Symbol- und Miniaturcache. Windows erstellt ihn neu; deine Dateien bleiben unberührt.
Falta la Papelera en el escritorio|Recycle Bin missing from the desktop|La Corbeille a disparu du bureau|Papierkorb fehlt auf dem Desktop
Sin vistas previas u Opciones de carpeta|No previews or Folder Options|Pas d'aperçus ni d'Options des dossiers|Keine Vorschau oder Ordneroptionen
El escritorio no aparece al iniciar sesión|The desktop does not appear at sign-in|Le bureau n'apparaît pas à l'ouverture de session|Der Desktop erscheint nach der Anmeldung nicht
La pantalla se queda en negro o se abre otro programa en lugar del escritorio.|The screen stays black, or another program opens instead of the desktop.|L'écran reste noir ou un autre programme s'ouvre à la place du bureau.|Der Bildschirm bleibt schwarz, oder statt des Desktops öffnet sich ein anderes Programm.
Vuelve a poner el Explorador de Windows como escritorio. No lo uses si cambiaste el escritorio a propósito.|Makes Windows Explorer the desktop again. Do not use it if you replaced the desktop on purpose.|Rétablit l'Explorateur Windows comme bureau. À éviter si vous avez remplacé le bureau volontairement.|Macht den Windows-Explorer wieder zum Desktop. Nicht verwenden, wenn du den Desktop absichtlich ersetzt hast.
Las fotos JPG se guardan como JFIF|JPG photos are saved as JFIF|Les photos JPG sont enregistrées en JFIF|JPG-Fotos werden als JFIF gespeichert
El navegador guarda las imágenes con la extensión .jfif.|The browser saves images with the .jfif extension.|Le navigateur enregistre les images avec l'extension .jfif.|Der Browser speichert Bilder mit der Endung .jfif.
Vuelve a asociar las imágenes JPEG con la extensión .jpg.|Links JPEG images to the .jpg extension again.|Associe à nouveau les images JPEG à l'extension .jpg.|Verknüpft JPEG-Bilder wieder mit der Endung .jpg.
Algunas páginas web no cargan|Some websites do not load|Certaines pages web ne se chargent pas|Manche Webseiten laden nicht
Una web no abre o lleva a una dirección antigua, pero el resto de Internet funciona.|A site does not open or goes to an old address, but the rest of the Internet works.|Un site ne s'ouvre pas ou mène à une ancienne adresse, mais le reste d'Internet fonctionne.|Eine Seite öffnet sich nicht oder führt zu einer alten Adresse, der Rest des Internets funktioniert.
Vacía la caché de direcciones (DNS). Es inmediato y no cambia tu configuración.|Clears the address (DNS) cache. It is instant and does not change your settings.|Vide le cache d'adresses (DNS). C'est immédiat et ne change pas votre configuration.|Leert den Adresscache (DNS). Das geht sofort und ändert deine Einstellungen nicht.
Windows usa un proxy que ya no existe|Windows uses a proxy that no longer exists|Windows utilise un proxy qui n'existe plus|Windows nutzt einen nicht mehr vorhandenen Proxy
Windows Update o la Store no conectan, aunque el navegador sí funciona.|Windows Update or the Store cannot connect, although the browser works.|Windows Update ou le Store ne se connectent pas, alors que le navigateur fonctionne.|Windows Update oder der Store verbinden sich nicht, obwohl der Browser funktioniert.
Quita el proxy de los servicios de Windows. Si tu empresa usa uno, no lo cambies.|Removes the proxy of the Windows services. If your company uses one, leave it.|Supprime le proxy des services Windows. Si votre entreprise en utilise un, n'y touchez pas.|Entfernt den Proxy der Windows-Dienste. Wenn deine Firma einen verwendet, ändere ihn nicht.
Conectado, pero sin Internet|Connected, but no Internet|Connecté, mais sans Internet|Verbunden, aber kein Internet
Restablece Winsock. Algunas VPN o filtros de red pueden necesitar reinstalarse.|Resets Winsock. Some VPNs or network filters may need to be reinstalled.|Réinitialise Winsock. Certains VPN ou filtres réseau devront peut-être être réinstallés.|Setzt Winsock zurück. Manche VPNs oder Netzwerkfilter müssen eventuell neu installiert werden.
La red sigue fallando|The network still fails|Le réseau ne fonctionne toujours pas|Das Netzwerk funktioniert weiterhin nicht
Errores de dirección IP o cortes que continúan tras probar los demás arreglos.|IP address errors or drops that continue after trying the other fixes.|Erreurs d'adresse IP ou coupures qui persistent après les autres corrections.|IP-Adressfehler oder Abbrüche, die trotz der anderen Korrekturen bleiben.
Restablece TCP/IP a sus valores iniciales. Si pusiste una dirección IP o DNS a mano, tendrás que volver a escribirlas; Leaf Core guarda antes una copia de la configuración.|Resets TCP/IP to its initial values. If you set an IP or DNS address by hand, you will have to enter it again; Leaf Core saves a copy of the settings first.|Réinitialise TCP/IP. Si vous aviez saisi une adresse IP ou DNS à la main, il faudra la saisir à nouveau ; Leaf Core enregistre d'abord une copie de la configuration.|Setzt TCP/IP auf die Anfangswerte zurück. Von Hand eingetragene IP- oder DNS-Adressen musst du neu eingeben; Leaf Core speichert vorher eine Kopie der Konfiguration.
El Firewall bloquea lo que no debe|The Firewall blocks what it should not|Le Pare-feu bloque ce qu'il ne devrait pas|Die Firewall blockiert das Falsche
Programas o juegos sin conexión por reglas antiguas o dañadas.|Programs or games without a connection because of old or damaged rules.|Programmes ou jeux sans connexion à cause de règles anciennes ou endommagées.|Programme oder Spiele ohne Verbindung wegen alter oder beschädigter Regeln.
Restaura las reglas originales del Firewall de Windows y lo deja activado. Se pierden las reglas añadidas por ti o por tus programas, pero antes se guarda una copia y puedes deshacerlo.|Restores the original Windows Firewall rules and leaves it on. Rules added by you or your programs are lost, but a copy is saved first and you can undo it.|Restaure les règles d'origine du Pare-feu Windows et le laisse activé. Les règles ajoutées par vous ou vos programmes sont perdues, mais une copie est enregistrée avant et vous pouvez annuler.|Stellt die ursprünglichen Regeln der Windows-Firewall wieder her und lässt sie aktiviert. Von dir oder Programmen hinzugefügte Regeln gehen verloren, vorher wird aber eine Kopie gespeichert und du kannst es rückgängig machen.
Windows Update se atasca o da error|Windows Update gets stuck or fails|Windows Update se bloque ou échoue|Windows Update hängt oder meldet Fehler
Actualizaciones que no se descargan, no se instalan o repiten el mismo error.|Updates that do not download, do not install or repeat the same error.|Mises à jour qui ne se téléchargent pas, ne s'installent pas ou répètent la même erreur.|Updates, die nicht geladen oder installiert werden oder denselben Fehler wiederholen.
Detiene Windows Update y aparta sus carpetas de descarga para que las cree de nuevo. El historial de actualizaciones quedará vacío. Las carpetas anteriores se conservan con el nombre .leafcore y ocupan espacio.|Stops Windows Update and sets its download folders aside so it creates them again. The update history will be empty. The previous folders are kept with the name .leafcore and take up space.|Arrête Windows Update et met de côté ses dossiers de téléchargement pour qu'il les recrée. L'historique des mises à jour sera vide. Les anciens dossiers sont conservés sous le nom .leafcore et occupent de l'espace.|Hält Windows Update an und legt seine Downloadordner beiseite, damit sie neu erstellt werden. Der Updateverlauf ist danach leer. Die bisherigen Ordner bleiben mit dem Namen .leafcore erhalten und belegen Speicherplatz.
Microsoft Store no abre o no descarga|Microsoft Store does not open or download|Microsoft Store ne s'ouvre pas ou ne télécharge pas|Microsoft Store öffnet oder lädt nicht
La Store se queda cargando o las aplicaciones no se instalan.|The Store keeps loading or apps do not install.|Le Store charge sans fin ou les applications ne s'installent pas.|Der Store lädt endlos oder Apps werden nicht installiert.
Vacía la caché de la Store y vuelve a registrarla. Tus aplicaciones se mantienen. La Store puede abrirse al terminar.|Clears the Store cache and registers it again. Your apps stay. The Store may open when it finishes.|Vide le cache du Store et le réenregistre. Vos applications sont conservées. Le Store peut s'ouvrir à la fin.|Leert den Store-Cache und registriert den Store neu. Deine Apps bleiben erhalten. Der Store öffnet sich danach eventuell.
La Configuración de Windows no se abre|Windows Settings does not open|Les Paramètres Windows ne s'ouvrent pas|Die Windows-Einstellungen öffnen sich nicht
La ventana de Configuración se cierra sola o no aparece.|The Settings window closes by itself or does not appear.|La fenêtre Paramètres se ferme seule ou n'apparaît pas.|Das Einstellungsfenster schließt sich von selbst oder erscheint nicht.
Vuelve a registrar la aplicación Configuración. Tus ajustes no cambian.|Registers the Settings app again. Your settings do not change.|Réenregistre l'application Paramètres. Vos réglages ne changent pas.|Registriert die Einstellungen-App neu. Deine Einstellungen ändern sich nicht.
Herramientas de Windows bloqueadas|Blocked Windows tools|Outils Windows bloqués|Gesperrte Windows-Tools
«El administrador ha deshabilitado...» al abrir el Administrador de tareas, el Registro u otras herramientas.|“Disabled by your administrator” when opening Task Manager, the Registry or other tools.|« Désactivé par votre administrateur » à l'ouverture du Gestionnaire des tâches, du Registre ou d'autres outils.|„Durch den Administrator deaktiviert“ beim Öffnen von Task-Manager, Registrierung oder anderen Tools.
Quita esos bloqueos, que a veces deja el software malicioso. Si el equipo es de tu empresa o centro, no lo cambies. Pasa también un análisis del antivirus.|Removes those blocks, which malware sometimes leaves behind. If the PC belongs to your company or school, leave them. Run an antivirus scan too.|Supprime ces blocages, parfois laissés par un logiciel malveillant. Si l'ordinateur appartient à votre entreprise ou école, n'y touchez pas. Lancez aussi une analyse antivirus.|Entfernt diese Sperren, die manchmal Schadsoftware hinterlässt. Gehört der PC deiner Firma oder Schule, ändere nichts. Führe auch einen Virenscan aus.
Microsoft Defender está desactivado|Microsoft Defender is turned off|Microsoft Defender est désactivé|Microsoft Defender ist deaktiviert
Una directiva impide que el antivirus de Windows funcione.|A policy prevents the Windows antivirus from working.|Une stratégie empêche l'antivirus de Windows de fonctionner.|Eine Richtlinie verhindert, dass der Windows-Virenschutz arbeitet.
Quita las directivas que desactivan Defender y actualiza sus definiciones. Tus exclusiones no cambian. Si usas otro antivirus, no lo necesitas.|Removes the policies that turn Defender off and updates its definitions. Your exclusions do not change. If you use another antivirus, you do not need this.|Supprime les stratégies qui désactivent Defender et met à jour ses définitions. Vos exclusions ne changent pas. Inutile si vous utilisez un autre antivirus.|Entfernt die Richtlinien, die Defender deaktivieren, und aktualisiert seine Definitionen. Deine Ausschlüsse bleiben. Mit einem anderen Virenschutz brauchst du das nicht.
La búsqueda no encuentra tus archivos|Search does not find your files|La recherche ne trouve pas vos fichiers|Die Suche findet deine Dateien nicht
Resultados incompletos o vacíos en Inicio y en el Explorador.|Incomplete or empty results in Start and Explorer.|Résultats incomplets ou vides dans Démarrer et l'Explorateur.|Unvollständige oder leere Ergebnisse in Start und Explorer.
Vuelve a crear el índice de búsqueda. Hasta que termine, los resultados serán incompletos y habrá más actividad de disco.|Builds the search index again. Until it finishes, results will be incomplete and there will be more disk activity.|Recrée l'index de recherche. Jusqu'à la fin, les résultats seront incomplets et le disque plus sollicité.|Erstellt den Suchindex neu. Bis dahin sind Ergebnisse unvollständig und der Datenträger ist stärker ausgelastet.
Errores de WMI|WMI errors|Erreurs WMI|WMI-Fehler
Programas de diagnóstico o de monitorización que fallan con errores de WMI.|Diagnostic or monitoring programs that fail with WMI errors.|Programmes de diagnostic ou de surveillance qui échouent avec des erreurs WMI.|Diagnose- oder Überwachungsprogramme, die mit WMI-Fehlern abbrechen.
Windows comprueba el repositorio WMI y solo lo reconstruye si está dañado, conservando los datos legibles.|Windows checks the WMI repository and only rebuilds it if it is damaged, keeping the readable data.|Windows vérifie le référentiel WMI et ne le reconstruit que s'il est endommagé, en conservant les données lisibles.|Windows prüft das WMI-Repository und baut es nur bei Schäden neu auf; lesbare Daten bleiben erhalten.
Textos con letras extrañas|Text with strange letters|Textes aux lettres étranges|Text mit seltsamen Zeichen
Letras cortadas, símbolos en lugar de texto o fuentes que no se ven bien.|Cut-off letters, symbols instead of text or fonts that look wrong.|Lettres coupées, symboles à la place du texte ou polices mal affichées.|Abgeschnittene Buchstaben, Symbole statt Text oder falsch dargestellte Schriften.
Borra la caché de fuentes para que Windows la cree de nuevo. Tus fuentes no se tocan.|Deletes the font cache so Windows creates it again. Your fonts are not touched.|Supprime le cache des polices pour que Windows le recrée. Vos polices ne sont pas touchées.|Löscht den Schriftartencache, damit Windows ihn neu erstellt. Deine Schriftarten bleiben unberührt.
Administrador de tareas|Task Manager|Gestionnaire des tâches|Task-Manager
Símbolo del sistema|Command Prompt|Invite de commandes|Eingabeaufforderung
Editor del Registro|Registry Editor|Éditeur du Registre|Registrierungs-Editor
Panel de control y Configuración|Control Panel and Settings|Panneau de configuration et Paramètres|Systemsteuerung und Einstellungen
Cuadro Ejecutar|Run box|Boîte Exécuter|Dialog „Ausführen“
Consolas de administración|Management consoles|Consoles de gestion|Verwaltungskonsolen
Restaurar sistema|System Restore|Restauration du système|Systemwiederherstellung
Protección en tiempo real|Real-time protection|Protection en temps réel|Echtzeitschutz
Antivirus|Antivirus|Antivirus|Virenschutz
Escritorio y Explorador|Desktop and Explorer|Bureau et Explorateur|Desktop und Explorer
Red e Internet|Network and Internet|Réseau et Internet|Netzwerk und Internet
Windows Update y aplicaciones|Windows Update and apps|Windows Update et applications|Windows Update und Apps
Sistema y seguridad|System and security|Système et sécurité|System und Sicherheit
Deshaciendo el cambio...|Undoing the change...|Annulation de la modification...|Änderung wird rückgängig gemacht...
Creando un punto de restauración...|Creating a restore point...|Création d'un point de restauration...|Wiederherstellungspunkt wird erstellt...
No se pudo crear el punto de restauración, así que no se ha cambiado nada. Puedes repetir sin él.|The restore point could not be created, so nothing was changed. You can repeat without it.|Le point de restauration n'a pas pu être créé : rien n'a été modifié. Vous pouvez recommencer sans lui.|Der Wiederherstellungspunkt konnte nicht erstellt werden, daher wurde nichts geändert. Du kannst es ohne ihn wiederholen.
La mayoría de los arreglos necesita permisos de administrador.|Most fixes need administrator rights.|La plupart des corrections nécessitent les droits d'administrateur.|Die meisten Korrekturen benötigen Administratorrechte.
Solucionadores de Windows|Windows troubleshooters|Dépannage Windows|Windows-Problembehandlung
¿Qué te está fallando?|What is failing?|Qu'est-ce qui ne va pas ?|Was funktioniert nicht?
Buscar un arreglo|Search for a fix|Rechercher une correction|Korrektur suchen
Abre los solucionadores de problemas en la Configuración de Windows.|Opens the troubleshooters in Windows Settings.|Ouvre les utilitaires de résolution des problèmes dans les Paramètres Windows.|Öffnet die Problembehandlung in den Windows-Einstellungen.
Detectado en este equipo|Detected on this PC|Détecté sur cet ordinateur|Auf diesem PC erkannt
Ningún arreglo coincide con la búsqueda.|No fix matches the search.|Aucune correction ne correspond à la recherche.|Keine Korrektur passt zur Suche.
Deshecho|Undone|Annulé|Rückgängig gemacht
Hecho con avisos|Done with notices|Terminé avec avis|Fertig mit Hinweisen
Hecho|Done|Terminé|Fertig
Detectado|Detected|Détecté|Erkannt
A revisar|To review|À vérifier|Prüfen
Arreglar|Fix|Corriger|Beheben
Deshacer|Undo|Annuler la correction|Rückgängig
Bloqueado: {0}|Blocked: {0}|Bloqué : {0}|Gesperrt: {0}
Windows no respondió a tiempo y se ha cancelado la operación. Reinicia y vuelve a probar.|Windows did not respond in time and the operation was cancelled. Restart and try again.|Windows n'a pas répondu à temps et l'opération a été annulée. Redémarrez et réessayez.|Windows hat nicht rechtzeitig geantwortet und der Vorgang wurde abgebrochen. Starte neu und versuche es erneut.
Cuando una directiva oculta el icono de la Papelera de reciclaje.|When a policy hides the Recycle Bin icon.|Quand une stratégie masque l'icône de la Corbeille.|Wenn eine Richtlinie das Papierkorbsymbol ausblendet.
Quita la directiva que oculta el icono. No vacía la Papelera.|Removes the policy that hides the icon. It does not empty the Recycle Bin.|Supprime la stratégie qui masque l'icône. La Corbeille n'est pas vidée.|Entfernt die Richtlinie, die das Symbol ausblendet. Der Papierkorb wird nicht geleert.
Cuando una directiva bloquea las miniaturas o las Opciones de carpeta.|When a policy blocks thumbnails or Folder Options.|Quand une stratégie bloque les miniatures ou les Options des dossiers.|Wenn eine Richtlinie Miniaturen oder die Ordneroptionen sperrt.
Quita esos bloqueos. Tus preferencias del Explorador no cambian.|Removes those blocks. Your File Explorer preferences do not change.|Supprime ces blocages. Vos préférences de l'Explorateur ne changent pas.|Entfernt diese Sperren. Deine Explorer-Einstellungen bleiben unverändert.
Internet se ha quedado pillado|The Internet connection is stuck|La connexion Internet est bloquée|Die Internetverbindung hängt
La conexión aparece activa, pero no responde o no llega a Internet.|The connection looks active but does not respond or does not reach the Internet.|La connexion semble active, mais ne répond pas ou n'atteint pas Internet.|Die Verbindung scheint aktiv, antwortet aber nicht oder erreicht das Internet nicht.
Vacía las cachés de red y renueva la dirección IP. Solo si sigue igual, reinicia el adaptador: la conexión se corta unos segundos y vuelve sola. No cambia tu configuración.|Clears the network caches and renews the IP address. Only if that is not enough, it restarts the adapter: the connection drops for a few seconds and comes back by itself. Your settings do not change.|Vide les caches réseau et renouvelle l'adresse IP. Seulement si cela ne suffit pas, redémarre la carte : la connexion se coupe quelques secondes et revient seule. Votre configuration ne change pas.|Leert die Netzwerk-Caches und erneuert die IP-Adresse. Nur wenn das nicht reicht, wird der Adapter neu gestartet: Die Verbindung bricht einige Sekunden ab und kommt von selbst zurück. Deine Einstellungen bleiben unverändert.
Último recurso, si «Internet se ha quedado pillado» no lo resuelve.|Last resort, if “The Internet connection is stuck” does not solve it.|Dernier recours, si « La connexion Internet est bloquée » ne suffit pas.|Letzter Ausweg, wenn „Die Internetverbindung hängt“ nicht hilft.
Windows no usa toda la RAM|Windows does not use all the RAM|Windows n'utilise pas toute la RAM|Windows nutzt nicht den ganzen RAM
El equipo tiene más memoria de la que Windows puede usar.|The PC has more memory than Windows can use.|L'ordinateur a plus de mémoire que Windows ne peut en utiliser.|Der PC hat mehr Speicher, als Windows nutzen kann.
Quita del arranque de Windows los límites de memoria y de procesadores. Antes guarda una copia y puedes deshacerlo. Si usas BitLocker, ten a mano la clave de recuperación.|Removes the memory and processor limits from the Windows boot settings. A copy is saved first and you can undo it. If you use BitLocker, keep your recovery key at hand.|Supprime du démarrage de Windows les limites de mémoire et de processeurs. Une copie est enregistrée avant et vous pouvez annuler. Si vous utilisez BitLocker, gardez la clé de récupération à portée de main.|Entfernt die Speicher- und Prozessorlimits aus dem Windows-Start. Vorher wird eine Kopie gespeichert und du kannst es rückgängig machen. Wenn du BitLocker nutzt, halte den Wiederherstellungsschlüssel bereit.
No hay memoria virtual|There is no virtual memory|Il n'y a pas de mémoire virtuelle|Kein virtueller Speicher
Windows no tiene archivo de paginación: puede avisar de memoria insuficiente o cerrar programas.|Windows has no page file: it may warn about low memory or close programs.|Windows n'a pas de fichier d'échange : il peut signaler un manque de mémoire ou fermer des programmes.|Windows hat keine Auslagerungsdatei: Es kann vor wenig Speicher warnen oder Programme schließen.
Vuelve a crear el archivo de paginación, administrado por Windows. Si lo quitaste a propósito, no lo necesitas.|Creates the page file again, managed by Windows. If you removed it on purpose, you do not need this.|Recrée le fichier d'échange, géré par Windows. Si vous l'avez supprimé volontairement, vous n'en avez pas besoin.|Erstellt die Auslagerungsdatei neu, von Windows verwaltet. Wenn du sie absichtlich entfernt hast, brauchst du das nicht.
El servicio de Windows que necesita este arreglo está desactivado en este equipo. Leaf Core no lo activa.|The Windows service this fix needs is disabled on this PC. Leaf Core does not enable it.|Le service Windows nécessaire à cette correction est désactivé sur cet ordinateur. Leaf Core ne l'active pas.|Der für diese Korrektur nötige Windows-Dienst ist auf diesem PC deaktiviert. Leaf Core aktiviert ihn nicht.
Este equipo no incluye el componente de Windows que repara este arreglo.|This PC does not have the Windows component this fix repairs.|Cet ordinateur ne possède pas le composant Windows que cette correction répare.|Dieser PC enthält die Windows-Komponente nicht, die diese Korrektur repariert.
La placa detecta {0} ({1}) y Windows usa {2}. Si instalaste más, la placa no la ve: revisa los módulos y la BIOS.|The motherboard detects {0} ({1}) and Windows uses {2}. If you installed more, the motherboard does not see it: check the modules and the BIOS.|La carte mère détecte {0} ({1}) et Windows utilise {2}. Si vous en avez installé plus, elle ne la voit pas : vérifiez les barrettes et le BIOS.|Das Mainboard erkennt {0} ({1}), Windows nutzt {2}. Falls mehr eingebaut ist, sieht das Mainboard es nicht: Prüfe Module und BIOS.
El arranque limita Windows: {0}. Usa {1} de {2}.|The boot settings limit Windows: {0}. It uses {1} of {2}.|Le démarrage limite Windows : {0}. Il utilise {1} sur {2}.|Der Start begrenzt Windows: {0}. Genutzt werden {1} von {2}.
Windows usa {0} de {1} sin ningún límite propio. Revisa la BIOS, la colocación de los módulos y el máximo de tu edición de Windows.|Windows uses {0} of {1} and sets no limit itself. Check the BIOS, how the modules are seated and the maximum of your Windows edition.|Windows utilise {0} sur {1} sans aucune limite propre. Vérifiez le BIOS, la position des barrettes et le maximum de votre édition de Windows.|Windows nutzt {0} von {1} ohne eigenes Limit. Prüfe das BIOS, den Sitz der Module und das Maximum deiner Windows-Edition.
Windows usa {0} de {1}. Abre Leaf Core como administrador para comprobar si lo limita el arranque.|Windows uses {0} of {1}. Open Leaf Core as administrator to check whether the boot settings limit it.|Windows utilise {0} sur {1}. Ouvrez Leaf Core en tant qu'administrateur pour vérifier si le démarrage le limite.|Windows nutzt {0} von {1}. Öffne Leaf Core als Administrator, um zu prüfen, ob der Start es begrenzt.
Windows confirma que hay salida a Internet.|Windows confirms there is Internet access.|Windows confirme l'accès à Internet.|Windows bestätigt den Internetzugang.
{0} está bien configurado. Este equipo no comprueba la salida a Internet.|{0} is set up correctly. This PC does not check Internet access.|{0} est bien configuré. Cet ordinateur ne vérifie pas l'accès à Internet.|{0} ist richtig eingerichtet. Dieser PC prüft den Internetzugang nicht.
No hay ninguna red conectada. Revisa el cable, el Wi-Fi o el modo avión.|No network is connected. Check the cable, the Wi-Fi or airplane mode.|Aucun réseau n'est connecté. Vérifiez le câble, le Wi-Fi ou le mode avion.|Kein Netzwerk verbunden. Prüfe Kabel, WLAN oder Flugmodus.
{0} no ha recibido una dirección IP del router.|{0} has not received an IP address from the router.|{0} n'a pas reçu d'adresse IP du routeur.|{0} hat vom Router keine IP-Adresse erhalten.
{0} no tiene puerta de enlace, así que no puede salir a Internet.|{0} has no gateway, so it cannot reach the Internet.|{0} n'a pas de passerelle et ne peut donc pas accéder à Internet.|{0} hat kein Gateway und erreicht das Internet daher nicht.
{0} no tiene servidores DNS.|{0} has no DNS servers.|{0} n'a pas de serveurs DNS.|{0} hat keine DNS-Server.
{0} está conectado, pero sin salida a Internet.|{0} is connected, but without Internet access.|{0} est connecté, mais sans accès à Internet.|{0} ist verbunden, aber ohne Internetzugang.
Vaciando las cachés de red...|Clearing the network caches...|Vidage des caches réseau...|Netzwerk-Caches werden geleert...
Renovando la dirección IP...|Renewing the IP address...|Renouvellement de l'adresse IP...|IP-Adresse wird erneuert...
Reiniciando el adaptador de red...|Restarting the network adapter...|Redémarrage de la carte réseau...|Netzwerkadapter wird neu gestartet...
Windows ya tenía conexión. Solo se han vaciado las cachés de red.|Windows already had a connection. Only the network caches were cleared.|Windows avait déjà une connexion. Seuls les caches réseau ont été vidés.|Windows hatte bereits eine Verbindung. Es wurden nur die Netzwerk-Caches geleert.
Resuelto al vaciar las cachés de red.|Solved by clearing the network caches.|Résolu en vidant les caches réseau.|Behoben durch Leeren der Netzwerk-Caches.
Resuelto al renovar la dirección IP.|Solved by renewing the IP address.|Résolu en renouvelant l'adresse IP.|Behoben durch Erneuern der IP-Adresse.
Resuelto al reiniciar el adaptador de red.|Solved by restarting the network adapter.|Résolu en redémarrant la carte réseau.|Behoben durch Neustart des Netzwerkadapters.
Sigue sin Internet. Reinicia el router; si no basta, prueba «Conectado, pero sin Internet» y después «La red sigue fallando».|Still no Internet. Restart the router; if that is not enough, try “Connected, but no Internet” and then “The network still fails”.|Toujours pas d'Internet. Redémarrez le routeur ; si cela ne suffit pas, essayez « Connecté, mais sans Internet » puis « Le réseau ne fonctionne toujours pas ».|Weiterhin kein Internet. Starte den Router neu; falls das nicht reicht, probiere „Verbunden, aber kein Internet“ und danach „Das Netzwerk funktioniert weiterhin nicht“.
DETALLES TÉCNICOS|TECHNICAL DETAILS|DÉTAILS TECHNIQUES|TECHNISCHE DETAILS
Detalles técnicos: {0}|Technical details: {0}|Détails techniques : {0}|Technische Details: {0}
Se restaurará lo que había antes del arreglo, según la copia que guardó Leaf Core.|What was there before the fix will be restored from the copy Leaf Core saved.|L'état précédant la correction sera restauré à partir de la copie enregistrée par Leaf Core.|Der Stand vor der Korrektur wird aus der von Leaf Core gespeicherten Kopie wiederhergestellt.
La barra de tareas desaparecerá unos segundos y se cerrarán las ventanas de carpetas.|The taskbar will disappear for a few seconds and folder windows will close.|La barre des tâches disparaîtra quelques secondes et les fenêtres de dossiers se fermeront.|Die Taskleiste verschwindet einige Sekunden und Ordnerfenster werden geschlossen.
Tendrás que reiniciar Windows para terminar. Leaf Core no lo reiniciará.|You will have to restart Windows to finish. Leaf Core will not restart it.|Vous devrez redémarrer Windows pour terminer. Leaf Core ne le redémarrera pas.|Zum Abschließen musst du Windows neu starten. Leaf Core startet es nicht neu.
Restaurar sistema está desactivado en este equipo, así que no se creará un punto de restauración.|System Restore is turned off on this PC, so no restore point will be created.|La restauration du système est désactivée sur cet ordinateur : aucun point de restauration ne sera créé.|Die Systemwiederherstellung ist auf diesem PC deaktiviert, daher wird kein Wiederherstellungspunkt erstellt.
¿Deshacer este arreglo?|Undo this fix?|Annuler cette correction ?|Diese Korrektur rückgängig machen?
¿Aplicar este arreglo?|Apply this fix?|Appliquer cette correction ?|Diese Korrektur anwenden?
Crear antes un punto de restauración|Create a restore point first|Créer d'abord un point de restauration|Vorher einen Wiederherstellungspunkt erstellen
Reparación completa|Full repair|Réparation complète|Vollreparatur
Arreglos|Fixes|Corrections|Korrekturen
Elige lo que falla. Cada arreglo explica qué cambia y pide confirmación.|Choose what is failing. Each fix explains what it changes and asks first.|Choisissez ce qui ne va pas. Chaque correction explique ce qu'elle change et demande confirmation.|Wähle, was nicht funktioniert. Jede Korrektur erklärt, was sie ändert, und fragt vorher.
Arreglo de Windows|Windows fix|Correction de Windows|Windows-Korrektur
'''
def esc(s): return s.replace('"', '\\"') if '\\"' not in s else s
rows = [l.split('|') for l in R.strip('\n').split('\n')]
out = ['// Generated by tools/lang_table.py: edit that file, not this one.',
       '// Spanish key (as written in the source), English, French, German.',
       'const Row kRows[] = {']
for r in rows:
    assert len(r) == 4, r
    out.append('{ ' + ', '.join('L"%s"' % c for c in r) + ' },')
p = pathlib.Path(__file__).resolve().parent.parent / 'src' / 'core' / 'LangTable.inc'
out.append('};')
p.write_text('\n'.join(out) + '\n', encoding='utf-8-sig', newline='\n')
print(len(rows), 'rows')
