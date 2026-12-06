#!/usr/bin/env bash

set -u

PROJECT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
CLIENT="${PROJECT_DIR}/build/pso_client"
SERVER_HOST="${PSO_SERVER_HOST:-127.0.0.1}"
SERVER_PORT="${PSO_SERVER_PORT:-50067}"

if [[ ! -x "$CLIENT" ]]; then
    printf 'Nu gasesc clientul compilat: %s\n' "$CLIENT" >&2
    printf 'Compileaza proiectul cu: cmake --build "%s/build"\n' "$PROJECT_DIR" >&2
    exit 1
fi

run_client() {
    "$CLIENT" --host "$SERVER_HOST" --port "$SERVER_PORT" "$@"
    local result=$?
    if (( result != 0 )); then
        printf '\nComanda a esuat (cod %d). Verifica serverul si datele introduse.\n' \
            "$result"
    fi
}

read_job_id() {
    printf 'ID job: '
    read -r JOB_ID
    if [[ ! "$JOB_ID" =~ ^[0-9]+$ ]]; then
        printf 'ID-ul jobului trebuie sa fie un numar intreg pozitiv.\n'
        return 1
    fi
}

while true; do
    printf '\n'
    printf '========================================\n'
    printf '       PSO - SISTEM DISTRIBUIT\n'
    printf '========================================\n'
    printf 'Server: %s:%s\n\n' "$SERVER_HOST" "$SERVER_PORT"
    printf '1) Afiseaza agentii\n'
    printf '2) Afiseaza joburile\n'
    printf '3) Trimite un job\n'
    printf '4) Verifica statusul unui job\n'
    printf '5) Anuleaza un job\n'
    printf '6) Schimba serverul\n'
    printf '0) Iesire\n'
    printf '\nAlege o optiune: '

    if ! read -r choice; then
        printf '\n'
        break
    fi

    case "$choice" in
        1)
            run_client agents
            ;;
        2)
            run_client jobs
            ;;
        3)
            printf 'Calcul: sum, fibonacci, factorial, prime, sort\nText: uppercase, lowercase, word_count\nTemporizare: sleep\n\nTip job: '
            read -r job_type
            case "$job_type" in
                sleep|sum|uppercase|fibonacci|factorial|prime|lowercase|word_count|sort) ;;
                *)
                    printf 'Tip de job necunoscut.\n'
                    continue
                    ;;
            esac

            printf 'Payload: '
            read -r payload
            printf 'Prioritate (-100..100, implicit 0): '
            read -r priority
            priority="${priority:-0}"
            if [[ ! "$priority" =~ ^-?[0-9]+$ ]] ||
                (( priority < -100 || priority > 100 )); then
                printf 'Prioritatea trebuie sa fie intre -100 si 100.\n'
                continue
            fi

            run_client submit "$job_type" "$payload" --priority "$priority"
            ;;
        4)
            if read_job_id; then
                run_client status "$JOB_ID"
            fi
            ;;
        5)
            if read_job_id; then
                run_client cancel "$JOB_ID"
            fi
            ;;
        6)
            printf 'Adresa serverului: '
            read -r SERVER_HOST
            if [[ -z "$SERVER_HOST" ]]; then
                SERVER_HOST="127.0.0.1"
            fi

            printf 'Portul serverului: '
            read -r SERVER_PORT
            SERVER_PORT="${SERVER_PORT:-50067}"
            if [[ ! "$SERVER_PORT" =~ ^[0-9]+$ ]] ||
                (( SERVER_PORT < 1 || SERVER_PORT > 65535 )); then
                printf 'Port invalid; se pastreaza portul implicit 50067.\n'
                SERVER_PORT=50067
            fi
            ;;
        0)
            break
            ;;
        *)
            printf 'Optiune invalida. Alege un numar din meniu.\n'
            ;;
    esac

    printf '\nApasa Enter pentru a continua...'
    read -r _
done

printf 'La revedere!\n'
