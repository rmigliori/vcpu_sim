#!/usr/bin/env python3
"""oracolo.py — dai casi di un sorgente VC, i due chiamanti dell'oracolo (§3.129).

    python3 tools/oracolo.py --vc out/vc --sorgente tests/vc/segno.c
                             --casi tests/vc/segno.casi
                             --main-c segno_main.c --chiamante segno_chiamante.vasm

--- COSA FA ---

Il file dei casi ha una chiamata per riga, `paga(-1)`. Ne escono due programmi
che fanno le stesse chiamate nello stesso ordine:

  il main in C      per gcc -m32, compilato insieme al sorgente VC. Stampa
                    (long long) di ogni risultato, una riga per chiamata
  il chiamante      per vcpu_sim, linkato col sorgente compilato da vc. Mette
  .vasm             gli argomenti in r1..r4, fa call e dumps r1

cmake/oracolo_check.cmake li esegue e confronta i numeri. Il valore atteso lo
da' gcc: nessun numero e' scritto a mano.

--- GLI ARGOMENTI, E PERCHE' QUI SI CONTROLLANO I TIPI ---

Un argomento e' una costante: un uint32 col suffisso u (5u, 0xFFFFFFFFu), un
sint32 senza (-5, 2147483647), un boolean TRUE o FALSE. Il tipo deve essere
quello del parametro, che il generatore chiede a vc (vc --firme): e' la
regola di VC contro le mescolanze (§3.128), e insieme cio' che tiene onesti
i due lati. In C una costante dell'altro tipo si convertirebbe in silenzio
attraverso il prototipo; nel .vasm qualcuno dovrebbe rifare la conversione a
mano, ed e' li' che i due lati si separerebbero senza colpa di vc.

Con il tipo giusto il valore e' gia' quello del registro: un uint32 sta fra
0 e 2^32-1 (esteso con zeri), un sint32 fra -2^31 e 2^31-1 (esteso col
segno), e `li` lo carica cosi' com'e'. E' il patto sui registri di
src/vc/backend.c.

--- I PUNTATORI (§3.131) ---

Una funzione del sorgente puo' prendere o restituire un puntatore (vc
--firme scrive `LINK * togli(HEAD *)`), ma un caso no: un .casi non sa
passare un indirizzo, e stampare un puntatore direbbe dove il link ha messo
le cose, non se vc ha ragione. Le funzioni chiamate dai casi hanno solo
uint32, sint32 e boolean, e il main in C dichiara solo quelle: le altre
nominano tipi che il main non conosce.
"""

import argparse, os, re, subprocess, sys

FIRMA = re.compile(r"^(.+) (\w+)\((.*)\)$")
TIPI_DEI_CASI = ("uint32", "sint32", "boolean")
CHIAMATA = re.compile(r"^(\w+)\s*\((.*)\)$")
NUMERO = re.compile(r"^(-?)\s*(0[xX][0-9a-fA-F]+|[0-9]+)([uU]?)$")
MAX_ARGOMENTI = 4                   # la convenzione di chiamata: r1..r4


def firme(vc, sorgente):
    """Le funzioni del sorgente: nome -> (tipo restituito, [tipi dei parametri])."""
    r = subprocess.run([vc, "--firme", sorgente], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(f"oracolo: vc --firme {sorgente} e' fallito:\n{r.stderr}")
    out = {}
    for riga in r.stdout.splitlines():
        m = FIRMA.match(riga)
        if not m:
            sys.exit(f"oracolo: vc --firme: riga non riconosciuta: {riga}")
        ritorno, nome, parametri = m.groups()
        out[nome] = (ritorno, [] if parametri == "void" else parametri.split(", "))
    return out


def argomento(testo, tipo, dove):
    """Il valore del registro per una costante del tipo `tipo`."""
    if tipo == "boolean":
        if testo not in ("TRUE", "FALSE"):
            sys.exit(f"{dove}: '{testo}' per un boolean: si scrive TRUE o FALSE")
        return 1 if testo == "TRUE" else 0
    m = NUMERO.match(testo)
    if not m:
        sys.exit(f"{dove}: '{testo}' non e' una costante")
    meno, cifre, u = m.groups()
    if cifre[0] == "0" and len(cifre) > 1 and cifre[1] not in "xX":
        sys.exit(f"{dove}: '{testo}': le costanti ottali non sono VC")
    valore = int(cifre, 0)
    if tipo == "uint32":
        if not u or meno:
            sys.exit(f"{dove}: '{testo}' per un uint32: si scrive col suffisso u, senza meno")
        if valore > 0xFFFFFFFF:
            sys.exit(f"{dove}: '{testo}' non sta in uint32")
        return valore
    if tipo == "sint32":
        if u:
            sys.exit(f"{dove}: '{testo}' per un sint32: si scrive senza u")
        valore = -valore if meno else valore
        if not -2**31 <= valore < 2**31:
            sys.exit(f"{dove}: '{testo}' non sta in sint32")
        return valore
    sys.exit(f"{dove}: il tipo '{tipo}' l'oracolo non lo conosce")


def leggi_casi(path, funzioni):
    """[(testo della chiamata, nome, [valori dei registri])], nell'ordine."""
    casi = []
    with open(path) as f:
        for n, riga in enumerate(f, 1):
            testo = riga.split("#", 1)[0].strip()
            if not testo:
                continue
            dove = f"{path}:{n}"
            m = CHIAMATA.match(testo)
            if not m:
                sys.exit(f"{dove}: atteso nome(argomenti), trovato '{testo}'")
            nome, dentro = m.groups()
            if nome not in funzioni:
                sys.exit(f"{dove}: '{nome}' non e' una funzione del sorgente")
            ritorno, parametri = funzioni[nome]
            for t in [ritorno] + parametri:
                if t not in TIPI_DEI_CASI:
                    sys.exit(f"{dove}: '{nome}' ha un {t}: i casi chiamano solo funzioni "
                             f"di uint32, sint32 e boolean")
            testi = [a.strip() for a in dentro.split(",")] if dentro.strip() else []
            if len(testi) != len(parametri):
                sys.exit(f"{dove}: '{nome}' vuole {len(parametri)} argomenti, "
                         f"ne ha {len(testi)}")
            valori = [argomento(a, t, dove) for a, t in zip(testi, parametri)]
            casi.append((testo, nome, valori))
    if not casi:
        sys.exit(f"{path}: nessun caso")
    return casi


def scrivi_main_c(path, casi_path, sorgente, funzioni, casi):
    with open(path, "w") as f:
        f.write(f"/* {os.path.basename(path)}: GENERATO da tools/oracolo.py da "
                f"{os.path.basename(casi_path)},\n"
                f" * non si modifica a mano. Si compila con {os.path.basename(sorgente)} "
                f"e -include\n * src/vc/gcc/vc_tipi.h. */\n"
                "#include <stdio.h>\n\n")
        chiamate = {nome for _, nome, _ in casi}
        for nome, (ritorno, parametri) in funzioni.items():
            if nome in chiamate:
                f.write(f"{ritorno} {nome}({', '.join(parametri) or 'void'});\n")
        f.write("\nint main(void)\n{\n")
        for testo, _, _ in casi:
            f.write(f'  printf("%lld\\n", (long long){testo});\n')
        f.write("  return 0;\n}\n")


def scrivi_chiamante(path, casi_path, funzioni, casi):
    with open(path, "w") as f:
        f.write(f"; {os.path.basename(path)}: GENERATO da tools/oracolo.py da "
                f"{os.path.basename(casi_path)},\n"
                f"; non si modifica a mano.\n\n"
                "  .data\nstack:  .space 64\nstack_top:\n\n"
                "  .text\n  .global main\n")
        for nome in funzioni:
            f.write(f"  .extern {nome}\n")
        f.write("main:\n  li r14, stack_top\n")
        for testo, nome, valori in casi:
            f.write(f"\n; {testo}\n")
            for i, v in enumerate(valori):
                f.write(f"  li r{i + 1}, {v}\n")
            f.write(f"  call {nome}\n  dumps r1\n")
        f.write("  halt\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--vc", required=True)
    ap.add_argument("--sorgente", required=True)
    ap.add_argument("--casi", required=True)
    ap.add_argument("--main-c", required=True)
    ap.add_argument("--chiamante", required=True)
    a = ap.parse_args()

    funzioni = firme(a.vc, a.sorgente)
    for nome, (_, parametri) in funzioni.items():
        if len(parametri) > MAX_ARGOMENTI:
            sys.exit(f"oracolo: '{nome}' ha piu' di {MAX_ARGOMENTI} parametri")
    casi = leggi_casi(a.casi, funzioni)
    scrivi_main_c(a.main_c, a.casi, a.sorgente, funzioni, casi)
    scrivi_chiamante(a.chiamante, a.casi, funzioni, casi)


if __name__ == "__main__":
    main()
