<div align="center">

# PSO Distributed Job System

**Un sistem distribuit de execuție a sarcinilor, scris în C++17, pentru Linux și rețele LAN.**

`TCP sockets` · `Client / Server / Agent` · `Priority + FIFO` · `Heartbeat` · `CLI` · `CMake`

</div>

---

## Despre proiect

Un server central primește sarcini prin TCP, le plasează într-o coadă și le distribuie automat agenților Linux disponibili. Agenții execută sarcinile, trimit periodic informații despre activitate și raportează rezultatele. Administrarea se face **exclusiv din terminal**, prin `pso_client`.

Acest proiect continuă ideea inițială din `ServerHandler.cpp` / `Agent.cpp` și implementează componentele care lipseau: planificarea, execuția, monitorizarea, anularea și clientul de comandă. Clasele inițiale au fost păstrate în `docs/` drept referință istorică; aplicația actuală folosește implementarea din `src/`.

Componentele principale sunt organizate orientat pe obiecte: `Server`, `Agent`
și `Client` își păstrează configurația și expun metodele de pornire în headerele
din `include/`. Implementările metodelor sunt în fișierele `.cpp` din `src/`.

## Funcționalități

| Componentă | Implementare |
|---|---|
| Server TCP | Ascultă implicit pe `0.0.0.0:50067` (accesibil din LAN) |
| Planificator | **Prioritate descrescătoare**; la aceeași prioritate, **FIFO** |
| Coada joburilor | `queued` → `assigned` → `running` → `finished / failed / cancelled` |
| Registru agenți | ID, nume, stare `ready / busy / down`, CPU, RAM, tag-uri, load |
| Heartbeat | Periodic, implicit la 2 secunde; raportează progresul și primește semnalul de anulare |
| Liveness | Agentul este declarat `down` dacă nu trimite heartbeat în intervalul configurat |
| Capabilități | Joburile pot solicita un număr minim de nuclee, memorie și tag-uri |
| API | `RegisterAgent`, `DispatchJob`, `GetJobStatus`, `CancelJob`, `ListAgents`, `ListJobs`, `Heartbeat`, `GetAssignment`, `JobResult` |
| Interfață | Meniu interactiv Bash în terminal și CLI Linux; fără GUI sau browser |
| Securitate demonstrativă | Cheie comună opțională `PSO_TOKEN`; fără execuție arbitrară de shell |

## Arhitectură

```text
                          LAN / Ethernet / Wi-Fi

   +-------------------+                  +--------------------------+
   | Client CLI        |  JSON / TCP      | Server central           |
   | pso_client        | ---------------->| pso_server               |
   | submit/status/... |                  |                          |
   +-------------------+                  | Registru agenți          |
                                          | Coada de joburi          |
                                          | Scheduler (priority/FIFO)|
                                          +------------+-------------+
                                                       ^
                             Register / Heartbeat /   |   Job / Result
                                  GetAssignment       |
                       +-------------------------------+-------------+
                       |                               |             |
                +------+-------+                +------+-------+     ...
                | Agent Linux 1 |                | Agent Linux 2 |
                | pso_agent     |                | pso_agent     |
                | ready / busy  |                | ready / busy  |
                +--------------+                +--------------+
```

**Protocol:** un obiect JSON pe linie, încadrat prin `\n`, transmis prin socket TCP. Fiecare cerere deschide o conexiune, primește un răspuns JSON și închide conexiunea. Serverul poate procesa cereri simultane folosind threaduri; datele distribuite sunt protejate prin mutex.

## Cerințe

- Linux: Ubuntu, Debian, Kali sau distribuție similară; Linux în WSL poate funcționa local, dar accesul din LAN depinde de configurarea rețelei WSL.
- Compilator C++17: GCC / G++.
- CMake **3.16+**, Make.
- Headerele **Boost.PropertyTree** (`libboost-dev`); nu este necesară instalarea `nlohmann/json`.
- Python 3 (doar pentru testele automate, nu pentru aplicație).

```bash
sudo apt update
sudo apt install -y build-essential cmake libboost-dev python3
```

## Instalare

```bash
git clone https://github.com/UTILIZATORUL_TAU/Proiect_PSO_Processing_System.git
cd Proiect_PSO_Processing_System
cmake -S . -B build
cmake --build build -j$(nproc)
```

După compilare apar trei executabile în `build/`: `pso_server`, `pso_agent` și `pso_client`.

> Dacă ai descărcat ZIP-ul proiectului, extrage-l și rulează comenzile `cmake` din directorul extras; nu ai nevoie de `git clone`.

## Pornire rapidă — pe același calculator

Deschide **trei terminale**.

**Terminal 1 — server**

```bash
./build/pso_server --bind 0.0.0.0 --port 50067
```

**Terminal 2 — agent**

```bash
./build/pso_agent --host 127.0.0.1 --name agent-local --tags cpu,math
```

**Terminal 3 — client**

```bash
./build/pso_client agents
./build/pso_client submit sum '10,20,30' --priority 5
./build/pso_client jobs
./build/pso_client status 1
```

Rezultat așteptat pentru exemplul cu `sum`: `state: finished`, `result: 60`.

## Utilizare în LAN (pe calculatoare diferite)

Să presupunem că IP-ul local al calculatorului cu serverul este `192.168.1.10`, iar agentul rulează pe un alt calculator din aceeași rețea.

**Pe calculatorul server:**

```bash
hostname -I
./build/pso_server --bind 0.0.0.0 --port 50067
```

**Pe alt calculator Linux, cu agentul:**

```bash
./build/pso_agent --host 192.168.1.10 --port 50067 --name worker-02 --tags cpu,math
```

**De pe oricare calculator Linux din LAN, cu clientul:**

```bash
./build/pso_client --host 192.168.1.10 agents
./build/pso_client --host 192.168.1.10 submit fibonacci 35 --priority 10
./build/pso_client --host 192.168.1.10 status 1
```

IP-ul `192.168.1.10` este **doar un exemplu**; înlocuiește-l cu IP-ul real obținut prin `hostname -I` sau `ip -4 addr`. Toate mașinile trebuie să poată comunica prin TCP pe portul ales și să aibă o versiune compilată a proiectului. Dacă UFW este activ, permite portul **doar din subrețeaua ta de încredere**, de exemplu:

```bash
sudo ufw allow from 192.168.1.0/24 to any port 50067 proto tcp
```

Recomandat: pe server și pe agenți/clienți setează **aceeași cheie**, înainte de pornire:

```bash
export PSO_TOKEN='schimba-cu-o-cheie-lunga-si-aleatoare'
```

Variabila trebuie setată în terminalul *fiecărui* proces; dacă nu este setată pe server, acesta acceptă cereri fără autentificare (doar pentru un laborator LAN de încredere). Cheia trece prin TCP **în clar**: aceasta nu este o soluție sigură pentru internet, rețele nesigure sau medii de producție. Pentru a expune sistemul în afara LAN-ului, trebuie adăugate TLS și autentificare solidă.

## Comenzile disponibile

Toate comenzile acceptă opțional `--host IP --port PORT` **înainte** de subcomandă.

```bash
# Agenți și joburi
./build/pso_client agents
./build/pso_client jobs

# Tipuri de sarcini (implementate, sigure pentru laborator)
./build/pso_client submit sleep 10
./build/pso_client submit sum '1,2,3,4'
./build/pso_client submit uppercase 'hello linux'
./build/pso_client submit lowercase 'HELLO Linux'
./build/pso_client submit word_count 'un exemplu simplu'
./build/pso_client submit sort '7,-2,4,7'
./build/pso_client submit factorial 10
./build/pso_client submit prime 97
./build/pso_client submit fibonacci 40

# Prioritate: -100..100 (valoarea mai mare = prioritate mai mare)
./build/pso_client submit sleep 5 --priority 20

# Filtrare după caracteristicile agentului
./build/pso_client submit sum '2,4,6' --cpu 2 --ram 1024 --tags math

# Status și anulare
./build/pso_client status 1
./build/pso_client cancel 1
```

### Meniu interactiv Bash

Pornește interfața cu meniu din terminal:

```bash
bash tools/pso_menu.sh
```

Meniul permite listarea agenților/joburilor, trimiterea sarcinilor și
consultarea/anularea unui job. Serverul și cel puțin un agent trebuie să fie
deja pornite în terminale separate. Pentru alt server, alege opțiunea
**„Schimba serverul”** din meniu.

Un agent poate avea **un singur job activ**. Dacă niciun agent nu corespunde cerințelor de CPU/RAM/tag-uri, jobul rămâne în `queued`. Nu se execută comenzi de shell transmise prin rețea, pentru a evita transformarea serviciului într-un mecanism de execuție arbitrară la distanță.

### Cum funcționează prioritățile

O sarcină cu prioritatea `10` este selectată înaintea uneia cu prioritatea `2` **dacă ambele așteaptă și există un agent eligibil**. Între joburile cu aceeași prioritate este respectată ordinea de sosire (FIFO). Un job deja început **nu este întrerupt** de unul nou cu prioritate mai mare.

### Anulare și heartbeat

- `queued` → `cancelled` imediat.
- `assigned` → `cancelled` imediat, înainte de preluarea jobului (există o mică fereastră de concurență în care agentul l-ar putea fi preluat deja).
- `running` → `cancelling`; la următorul heartbeat agentul primește `cancel: true`, întrerupe cooperativ execuția și raportează `cancelled`.
- Când nu mai există heartbeat, agentul devine `down` și jobul neterminat poate fi repus în coadă în limita încercărilor. **Aceasta este o politică de tip at-least-once:** în caz de pierdere a comunicației, aceeași sarcină poate fi repetată. Folosește joburi idempotente dacă extinzi executorul.

### Recuperarea sarcinilor

Serverul salvează coada, rezultatele și numărul de încercări în `pso_jobs_50067.json` pentru portul implicit. Fișierul se află în directorul din care pornești serverul. Pentru a folosi aceeași coadă din directoare diferite, setează o cale absolută înainte de fiecare pornire.

```bash
export PSO_STATE_FILE="$HOME/pso_jobs.json"
./build/pso_server --port 50067
```

Agentul încearcă să se înregistreze din nou dacă pierde legătura. Pauza dintre înregistrări crește de la o secundă până la zece secunde. Recompilează și repornește agenții când actualizezi tipurile de sarcini.

La repornire, la pierderea agentului sau la o eroare de execuție, serverul poate redistribui sarcina unui agent compatibil. O atribuire expiră după trei minute, chiar dacă agentul încă trimite heartbeat. Execuția începe de la zero. Coloana `ATTEMPT` arată câte atribuiri au avut loc. După trei încercări nereușite, sarcina rămâne în starea `failed`. Sarcinile anulate rămân anulate. Rezultatele întârziate ale încercărilor anterioare sunt respinse.

`factorial` acceptă valori de la 0 la 20, iar `prime` verifică numere între 0 și 2147483647. `sort` ordonează crescător cel mult 1000 de întregi separați prin virgulă. `lowercase` transformă literele ASCII, iar `word_count` numără grupurile de caractere separate prin spații albe.

## Test automat

După compilare:

```bash
python3 tests/integration_test.py
```

Testul pornește un server și un agent local, verifică autentificarea, înregistrarea, joburile, prioritățile, filtrarea după taguri, rezultatele, anularea și erorile de protocol. Oprește forțat serverul și apoi agentul pentru a verifica recuperarea, apoi închide procesele.

## Structura proiectului

```text
PSO_Distributed_Job_System/
├── CMakeLists.txt
├── README.md
├── .gitignore
├── include/
│   ├── agent.h           # clasa Agent și metodele sale
│   ├── client.h          # clasa Client și metodele sale
│   ├── common.h          # JSON, sockets, RPC, funcții comune
│   ├── common.hpp        # include compatibil pentru common.h
│   └── server.h          # clasa Server și metodele sale
├── src/
│   ├── common.cpp        # transport TCP și serializare JSON
│   ├── server.cpp        # implementarea Server, scheduler, registry, API
│   ├── agent.cpp         # implementarea Agent, heartbeat și execuție
│   └── client.cpp        # implementarea Client și comenzile CLI
├── tools/
│   └── pso_menu.sh       # interfață interactivă Bash
├── tests/
│   └── integration_test.py
└── docs/
    ├── Agent.h           # clasele proiectului inițial (referință)
    ├── Agent.cpp
    ├── Logger.h
    └── Logger.cpp
```

## Limitări și posibile îmbunătățiri

Acesta este un **prototip didactic funcțional**, nu un orchestrator de producție:

- Schedulerul este simplu, iar execuția se face câte un job/agent; nu oferă rezervare efectivă a resurselor.
- Heartbeat-ul raportează un indicator simplificat de încărcare (`0`/`100`), nu utilizarea măsurată a CPU-ului.
- Nu există TLS, utilizatori, ACL sau limitare de rată; autentificarea prin cheie comună este adecvată doar pentru demonstrații pe o rețea de încredere.
- Serializarea folosește Boost.PropertyTree, care reprezintă scalarurile JSON ca **șiruri**; clientul Python/JavaScript trebuie să interpreteze corespunzător valorile.
- Posibile extensii: persistență SQLite, loguri structurate, retry configurabil, metrici reale CPU/RAM, statistici, TLS, identificatori de agent autentificați, expirarea sarcinilor, mai multe sloturi de execuție/agent.

---

<div align="center">

**Proiect C++17 pentru sisteme de operare / procesare distribuită — controlabil integral din terminalul Linux.**

</div>

## Pornire locală — comenzi pentru terminal

Dacă proiectul nu este compilat încă, rulează mai întâi:

```bash
cd "/home/kali/Documents/Proiect PSO/PSO_Distributed_Job_System"
cmake --build build -j"$(nproc)"
```

Deschide **trei terminale** în directorul proiectului și lasă primele două
procese pornite.

**Terminalul 1 — server:**

```bash
cd "/home/kali/Documents/Proiect PSO/PSO_Distributed_Job_System"
./build/pso_server --bind 127.0.0.1 --port 50067
```

**Terminalul 2 — agent:**

```bash
cd "/home/kali/Documents/Proiect PSO/PSO_Distributed_Job_System"
./build/pso_agent --host 127.0.0.1 --port 50067 --name local-worker
```

**Terminalul 3 — client:**

```bash
cd "/home/kali/Documents/Proiect PSO/PSO_Distributed_Job_System"
./build/pso_client agents
./build/pso_client submit fibonacci 40 --priority 10
./build/pso_client jobs
./build/pso_client status 1
./build/pso_client cancel 1
```

`fibonacci 40` se termină foarte repede; e posibil ca jobul să fie deja
finalizat înainte de comanda `cancel`. Pentru a testa anularea, trimite o
sarcină mai lungă:

```bash
./build/pso_client submit sleep 15
```

Folosește `job_id` afișat de comandă în loc de `JOB_ID`:

```bash
./build/pso_client jobs
./build/pso_client cancel JOB_ID
./build/pso_client status JOB_ID
```

Oprește serverul și agentul cu `Ctrl+C` când ai terminat.
