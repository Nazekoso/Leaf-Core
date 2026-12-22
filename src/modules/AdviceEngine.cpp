#include "AdviceEngine.h"

namespace Advice {
namespace {
constexpr wchar_t kStorage[] = L"ms-settings:storagesense", kRecovery[] = L"ms-settings:recovery", kTrouble[] = L"ms-settings:troubleshoot",
                  kUpdate[] = L"ms-settings:windowsupdate", kBackup[] = L"ms-settings:backup", kStore[] = L"ms-windows-store://pdp/?ProductId=9NBLGGH4NNS1",
                  kNetwork[] = L"ms-settings:network-status";
}

// i18n-table
Info Of(State s) {
    switch (s) {
    case State::CleanInUse: return { L"Otros programas los están usando ahora mismo, así que no se tocan. Cierra los programas que tengas abiertos y repite esta limpieza. Si siguen ahí, no pasa nada: se podrán borrar tras reiniciar Windows.", Retry | Place };
    case State::CleanDenied: return { L"Windows protege esos archivos. Con permisos de administrador se pueden borrar casi todos. Los que queden son de Windows y es normal dejarlos.", Elevate | Retry | Place };
    case State::CleanProtected: return { L"Windows los protege incluso con permisos de administrador. Es normal que queden algunos y no hace falta hacer nada. Puedes repetir la limpieza tras reiniciar Windows.", Retry | Place };
    case State::CleanFailed: return { L"Windows devolvió un error al borrarlos. Suele ser algo momentáneo: repite esta limpieza. Si se repite siempre con los mismos archivos, analiza el disco en Unidades.", Retry | Place };
    case State::CleanMissing: return { L"Windows no encuentra la carpeta de temporales o no es una carpeta normal, y Leaf Core no borra nada si no está seguro. Reinicia Windows y repite esta limpieza. Desde Almacenamiento también puedes limpiar los temporales.", Retry | Link, kStorage, L"Almacenamiento de Windows" };
    case State::CleanBin: return { L"Puede que haya un archivo en uso o que la papelera de alguna unidad esté dañada. Repite el vaciado. Si vuelve a fallar, abre la papelera y vacíala desde ahí: Windows dirá qué archivo lo impide.", Retry | Place };
    case State::CleanMgr: return { L"Esta herramienta falta en algunas versiones de Windows. La página Almacenamiento de la Configuración hace lo mismo.", Retry | Link, kStorage, L"Almacenamiento de Windows" };

    case State::RepairStart: return { L"Windows no pudo abrir su propia herramienta. Puede que un antivirus la bloquee o que falte el archivo. Repite este paso y, si no se abre, usa las opciones de recuperación de Windows, que pueden reinstalarlo sin borrar tus archivos.", Retry | Link, kRecovery, L"Opciones de recuperación" };
    case State::RepairAdmin: return { L"La herramienta necesita permisos de administrador para revisar los archivos de Windows.", Elevate | Retry };
    case State::RepairRestart: return { L"La herramienta terminó, pero Windows tiene cambios pendientes de un reinicio. Reinicia el equipo cuando te venga bien y repite este paso para confirmar que todo está en orden.", Retry | Log };
    case State::RepairSource: return { L"Windows no encontró los archivos buenos con los que reparar. Los descarga de Windows Update: comprueba que tienes conexión y que no hay actualizaciones a medias, y repite este paso.", Retry | Link | Log, kUpdate, L"Abrir Windows Update" };
    case State::RepairSpace: return { L"No hay espacio suficiente en la unidad de Windows. Libera espacio y repite este paso.", Retry | Link, kStorage, L"Almacenamiento de Windows" };
    case State::RepairSfc: return { L"Quedan archivos de Windows dañados o el comprobador no pudo terminar. Deja que acabe DISM RestoreHealth, reinicia el equipo y repite este paso: así suele poder repararlos. Si se repite, usa las opciones de recuperación.", Retry | Link | Log, kRecovery, L"Opciones de recuperación" };
    case State::RepairDism: return { L"Este paso de DISM no se pudo completar. Reinicia el equipo y repítelo con conexión a Internet. Si vuelve a fallar, las opciones de recuperación pueden reinstalar Windows sin borrar tus archivos.", Retry | Link | Log, kRecovery, L"Opciones de recuperación" };

    case State::FixFailed: return { L"Cierra otros programas o reinicia el equipo y vuelve a intentarlo. Si vuelve a fallar, prueba con los solucionadores de Windows.", Elevate | Retry | Link, kTrouble, L"Solucionadores de Windows" };
    case State::FixWarn: return { L"El arreglo se aplicó, pero algo quedó pendiente. Reinicia el equipo y comprueba si el problema sigue. Si sigue, repite el arreglo.", Retry | Link, kTrouble, L"Solucionadores de Windows" };
    case State::FixUnavailable: return { L"Leaf Core no puede aplicar este arreglo en este equipo. Windows tiene sus propios solucionadores para este tipo de problemas.", Link, kTrouble, L"Solucionadores de Windows" };

    case State::UpNetwork: return { L"No se pudo descargar. Comprueba tu conexión a Internet y vuelve a intentarlo.", Retry | Link, kNetwork, L"Abrir ajustes de red" };
    case State::UpHash: return { L"El archivo descargado no es el que se publicó, así que no se ha instalado por seguridad. Suele pasar cuando acaba de salir una versión nueva: vuelve a intentarlo dentro de unas horas.", Retry | Block };
    case State::UpGone: return { L"La lista puede haber cambiado desde la última búsqueda. Busca de nuevo para ver qué hay ahora.", Rescan | Block };
    case State::UpAdmin: return { L"El instalador de esta aplicación necesita permisos de administrador.", Elevate | Retry };
    case State::UpRestart: return { L"Hay que reiniciar Windows para terminar de instalarla. Reinicia cuando te venga bien y busca de nuevo.", Rescan };
    case State::UpInUse: return { L"Está abierta y su instalador no puede cambiarla. Ciérrala, también junto al reloj si tiene un icono ahí, y vuelve a intentarlo.", Retry };
    case State::UpBusy: return { L"Windows solo permite una instalación a la vez. Espera a que termine la otra y vuelve a intentarlo.", Retry };
    case State::UpSpace: return { L"No hay espacio suficiente para instalarla. Libera espacio y vuelve a intentarlo.", Retry | Link, kStorage, L"Almacenamiento de Windows" };
    case State::UpPolicy: return { L"Una directiva de este equipo no permite instalarla. Solo puede cambiarla quien lo administra. Mientras tanto puedes bloquearla para que deje de aparecer.", Block };
    case State::UpTimeout: return { L"El instalador no respondió. Puede que esperase una respuesta en una ventana oculta. Cierra la aplicación y vuelve a intentarlo, o actualízala desde la propia aplicación.", Retry | Block };
    case State::UpCancelled: return { L"Sigue la versión que tenías, o puede haber quedado a medias si el instalador ya había empezado. Vuelve a actualizarla para dejarla bien.", Retry };
    case State::UpNoId: return { L"El identificador de este paquete no se pudo leer completo y Leaf Core no actualiza a ciegas. Busca de nuevo o actualízala desde la propia aplicación. Si no quieres verla, bloquéala.", Rescan | Block };
    case State::UpFailed: return { L"El instalador de la aplicación devolvió un error. Cierra la aplicación y vuelve a intentarlo. Si se repite, actualízala desde la propia aplicación o descárgala de su página oficial.", Elevate | Retry | Block };
    case State::ScanMissing: return { L"Instala \"Instalador de aplicaciones\" desde Microsoft Store. Todas las apps, Limpieza y Reparar siguen funcionando con normalidad.", Rescan | Link, kStore, L"Abrir Microsoft Store" };
    case State::ScanFailed: return { L"Comprueba tu conexión a Internet y vuelve a buscar.", Rescan | Link, kNetwork, L"Abrir ajustes de red" };
    case State::DriveFake: return { L"No guardes nada importante en él. En Herramientas puedes ajustarlo a su capacidad real, borrándolo todo. Si lo has comprado hace poco, devuélvelo.", Tools };
    default: return {};
    }
}

// A disk that is failing cannot be repaired by a program: those say what to do with the data.
Info Of(DriveTools::Problem p) {
    using P = DriveTools::Problem;
    switch (p) {
    case P::Offline: return { L"Sanar lo vuelve a conectar. No se borra nada.", Heal };
    case P::ReadOnly: return { L"Sanar le quita el modo de solo lectura. No se borra nada.", Heal };
    case P::HardReadOnly: return { L"Esto no se arregla con un programa. Si tiene pestaña de bloqueo, muévela y analiza de nuevo. Si no la tiene, copia tus archivos a otro disco y sustitúyelo.", Drive | Analyse };
    case P::BootSector: return { L"Sanar la recupera con la copia que guarda el propio disco, sin tocar tus archivos. No la formatees.", Heal };
    case P::RawUnknown: return { L"Prueba con otro cable o puerto y analiza de nuevo. Si necesitas sus archivos, no escribas nada en ella y acude a un servicio de recuperación. Si no los necesitas, en Herramientas puedes dejarla como nueva, borrándolo todo.", Analyse | Tools };
    case P::BitLocker: return { L"Ábrela y escribe su contraseña o su clave de recuperación. Después analiza de nuevo.", Drive | Analyse };
    case P::FsSpot: case P::FsCheck: return { L"Sanar corrige los errores sin borrar tus archivos.", Heal };
    case P::FsOffline: return { L"Sanar programa la reparación para el próximo reinicio. Leaf Core no reiniciará el equipo.", Heal };
    case P::FsFailed: return { L"Cierra los programas que usen esta unidad y analiza de nuevo. Si vuelve a pasar, repara el sistema de archivos desde Herramientas.", Analyse | Tools };
    case P::BadSectors: return { L"Copia ya tus archivos importantes a otro disco. En Sectores puedes ver qué archivos están afectados. Un disco con zonas ilegibles puede ir a peor: conviene sustituirlo.", Sectors | Link, kBackup, L"Copia de seguridad" };
    case P::HealthBad: return { L"Ningún programa puede reparar un disco que está fallando. Copia tus archivos a otro disco hoy mismo y sustitúyelo.", Link, kBackup, L"Copia de seguridad" };
    case P::HealthWatch: return { L"El disco funciona, pero hay señales de desgaste. Ten una copia de tus archivos al día y analízalo de vez en cuando.", Analyse | Link, kBackup, L"Copia de seguridad" };
    case P::PendingBoot: return { L"Reinicia Windows cuando te venga bien: la comprobación se hará sola antes de arrancar. Después analiza de nuevo.", Analyse };
    default: return {};
    }
}
// end-table

State Clean(bool rootFailed, DWORD rootError, bool inUse, bool denied, bool failed, bool admin) {
    if (rootFailed) return rootError != ERROR_ACCESS_DENIED ? State::CleanMissing : admin ? State::CleanProtected : State::CleanDenied;
    if (failed) return State::CleanFailed;
    if (denied && !admin) return State::CleanDenied;
    return inUse ? State::CleanInUse : State::CleanProtected;
}

State Repair(bool dism, bool started, DWORD code) {
    if (code == ERROR_ELEVATION_REQUIRED || code == 0x800702E4) return State::RepairAdmin;
    if (!started) return State::RepairStart;
    switch (code) {
    case ERROR_SUCCESS_REBOOT_REQUIRED: case 0x800F082F: case 0x800F0923: return State::RepairRestart;
    case 0x800F081F: case 0x800F0906: case 0x800F0907: case 0x800F0950: case 0x800F0954: return State::RepairSource;
    case ERROR_DISK_FULL: case 0x80070070: case 0x800F0922: return State::RepairSpace;
    }
    return dism ? State::RepairDism : State::RepairSfc;
}

State Update(bool started, bool timedOut, bool cancelled, DWORD code) {
    if (cancelled) return State::UpCancelled;
    if (timedOut) return State::UpTimeout;
    if (code == ERROR_ELEVATION_REQUIRED) return State::UpAdmin;
    if (!started) return State::UpFailed;
    switch (code) {   // WinGet's documented return codes
    case 0x8A150008: case 0x8A150107: return State::UpNetwork;
    case 0x8A150011: return State::UpHash;
    case 0x8A150014: case 0x8A15002B: return State::UpGone;
    case 0x8A150019: return State::UpAdmin;
    case 0x8A150109: case 0x8A15010A: case 0x8A15010B: return State::UpRestart;
    case 0x8A150101: case 0x8A150103: return State::UpInUse;
    case 0x8A150102: return State::UpBusy;
    case 0x8A150105: return State::UpSpace;
    case 0x8A15010C: return State::UpCancelled;
    case 0x8A15010F: return State::UpPolicy;
    }
    return State::UpFailed;
}

}
