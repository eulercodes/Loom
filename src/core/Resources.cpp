#include "Resources.h"
#include <QtCore/qglobal.h>

// Q_INIT_RESOURCE must be used from the global namespace.
void loomInitResources()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    Q_INIT_RESOURCE(loom);
}
