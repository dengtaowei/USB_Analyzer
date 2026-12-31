#pragma once
#include "archive.h"

namespace uba::engine::charts {
// Snapshot for a worker. Only the server thread may commit or publish.
struct Inputs {
    Json session,archives,jobs;
    QHash<QString,Handle> cache;
};
Json prepare(Json args,Inputs,Progress &);
Json commit(Json candidate,Json archives);
Json get(QString id,Json archives);
Json list(QString sid);
Json present(QString sid,Json args,Json archives);
}
