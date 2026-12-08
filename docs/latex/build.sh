#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# Open Solar Energy — compilation LaTeX des documents (rapport, CGV)
#
# Usage :
#   docs/latex/build.sh docs/rapport-final/rapport-final.tex [sortie.pdf]
#
# Le script :
#   1. fabrique (une seule fois, dans build/latex/texmf-var) un format
#      pdflatex qui embarque les césures françaises ;
#   2. compile le document 3 fois (sommaire, renvois, pagination) ;
#   3. copie le PDF final à côté de la source (ou à l'emplacement demandé).
#
# Aucune installation système n'est nécessaire : babel-french et les césures
# françaises sont fournis dans docs/latex/texmf/ (LPPL, voir README).
# ---------------------------------------------------------------------------
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
TEXMF_HOME="$SCRIPT_DIR/texmf"
BUILD_ROOT="$REPO_ROOT/build/latex"
TEXMF_VAR="$BUILD_ROOT/texmf-var"

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <fichier.tex> [fichier.pdf de sortie]" >&2
    exit 2
fi

SRC="$1"
OUT="${2:-}"
[[ -f "$SRC" ]] || { echo "introuvable : $SRC" >&2; exit 2; }
SRC="$(cd "$(dirname "$SRC")" && pwd)/$(basename "$SRC")"
SRC_DIR="$(dirname "$SRC")"
JOB="$(basename "$SRC" .tex)"
JOB_DIR="$BUILD_ROOT/$JOB"
[[ -n "$OUT" ]] || OUT="$SRC_DIR/$JOB.pdf"

mkdir -p "$JOB_DIR" "$TEXMF_VAR/tex/generic/config"
JOB_DIR="$(cd "$JOB_DIR" && pwd)"

# ---------------------------------------------------------------------------
# 1. Format pdflatex avec césures françaises (cache : rebuild si absent)
# ---------------------------------------------------------------------------
if [[ ! -f "$TEXMF_VAR/web2c/pdftex/pdflatex.fmt" ]] \
   || [[ "$SCRIPT_DIR/texmf/tex/generic/hyph-utf8/patterns/tex/hyph-fr.tex" -nt "$TEXMF_VAR/web2c/pdftex/pdflatex.fmt" ]]; then
    cat > "$TEXMF_VAR/tex/generic/config/language.dat" <<'EOF'
english hyphen.tex % do not change!
french loadhyph-fr.tex
dumylang	dumyhyph.tex    % for testing a new language.
nohyphenation	zerohyph.tex    % a language with no patterns at all.
EOF
    echo "→ construction du format pdflatex (césures françaises)…"
    TEXMFVAR="$TEXMF_VAR" TEXMFHOME="$TEXMF_HOME" \
        fmtutil-user --byfmt pdflatex >"$JOB_DIR/fmtutil.log" 2>&1 || {
            echo "AVERTISSEMENT : échec du format personnalisé, repli sur le format système." >&2
            sed -n '1,20p' "$JOB_DIR/fmtutil.log" >&2
        }
fi

export TEXMFVAR="$TEXMF_VAR"
export TEXMFHOME="$TEXMF_HOME"
export TEXMFOUTPUT="$JOB_DIR"
# babel-french + césures: TEXINPUTS explicite (utile si TEXMFHOME est ignoré)
export TEXINPUTS="$SCRIPT_DIR//:$TEXMF_HOME/tex//:${TEXINPUTS:-}"

run_tex() {
    ( cd "$SRC_DIR" && pdflatex \
        -interaction=nonstopmode -halt-on-error \
        -file-line-error \
        -output-directory="$JOB_DIR" \
        "$(basename "$SRC")" )
}

echo "→ compilation de $JOB (3 passes)…"
for pass in 1 2 3; do
    if ! run_tex >"$JOB_DIR/pass$pass.log" 2>&1; then
        echo "ÉCHEC de la compilation (passe $pass) :" >&2
        grep -nE "^[^ ]+:[0-9]+:|^! |^l\.[0-9]+" "$JOB_DIR/pass$pass.log" | head -40 >&2 || true
        tail -30 "$JOB_DIR/pass$pass.log" >&2
        exit 1
    fi
done

# avertissements LaTeX utiles (à ne pas laisser passer)
if grep -qE "LaTeX Warning: (Reference|Citation).*undefined|There were undefined references" "$JOB_DIR/$JOB.log"; then
    echo "AVERTISSEMENT : références indéfinies — relancer/valider les \\label." >&2
    grep -nE "LaTeX Warning: (Reference|Citation)" "$JOB_DIR/$JOB.log" | head >&2
fi
if grep -q "Overfull \\\\hbox" "$JOB_DIR/$JOB.log"; then
    echo "AVERTISSEMENT : débordements de boîtes (Overfull \\hbox) :"
    grep -c "Overfull \\\\hbox" "$JOB_DIR/$JOB.log" || true
fi

cp "$JOB_DIR/$JOB.pdf" "$OUT"
echo "→ PDF : $OUT"
pdfinfo "$OUT" 2>/dev/null | grep -E "^Pages|^Page size" || true
