#include <stdio.h>
#include <string.h>
#include "sqlite3.h"

static int row(void *opaque, int columns, char **values, char **names)
{
    (void)names;
    unsigned *count = opaque;
    ++*count;
    for (int i = 0; i < columns; ++i) {
        if (i) putchar('|');
        fputs(values[i] ? values[i] : "NULL", stdout);
    }
    putchar('\n');
    return 0;
}

int main(void)
{
    sqlite3 *database = 0;
    if (strcmp(sqlite3_libversion(), "3.53.4") != 0) return 1;
    if (sqlite3_open(":memory:", &database) != SQLITE_OK) {
        fprintf(stderr, "open: %s\n", sqlite3_errmsg(database));
        sqlite3_close(database);
        return 2;
    }
    const char *query =
        "CREATE TABLE inventory(name TEXT PRIMARY KEY, count INTEGER);"
        "BEGIN; INSERT INTO inventory VALUES('lemon', 8), ('apple', 3), ('pear', 8); COMMIT;"
        "BEGIN; UPDATE inventory SET count=100 WHERE name='apple'; ROLLBACK;"
        "SELECT name, count FROM inventory WHERE count >= 5 ORDER BY count DESC, name;"
        "SELECT COUNT(*), SUM(count), CAST(AVG(count) AS REAL) FROM inventory;";
    unsigned rows = 0;
    char *error = 0;
    int status = sqlite3_exec(database, query, row, &rows, &error);
    if (status != SQLITE_OK) fprintf(stderr, "query: %s\n", error);
    sqlite3_free(error);
    int closed = sqlite3_close(database);
    return status == SQLITE_OK && closed == SQLITE_OK && rows == 3 ? 0 : 3;
}
