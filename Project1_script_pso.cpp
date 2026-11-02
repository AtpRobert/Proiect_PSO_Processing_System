#include "stdio.h"
#include "ServerHandler.h"
#include "Logger.h"

int main()
{
    ServerHandler server(50067);
    if (!server.start()) return 1;
    server.run();
    return 0;

}