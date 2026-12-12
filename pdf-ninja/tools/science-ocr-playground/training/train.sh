#!/usr/bin/env bash
# Fine-tunes the tessdata_best German model with an extended alphabet (science characters) on the generated lines.
# Same steps as tesstrain (Apache-2.0): line box files, .lstmf files (packed, training/pack_lines.py), unicharset
# merged with the start model,
# combine_lang_model, lstmtraining --continue_from with --old_traineddata.
#
#   training/train.sh <work dir> <lines dir> <run name> <max iterations> [learning rate] [continue checkpoint]
#
# Requires: tesseract 5.5.4 with training tools on PATH, tessdata_best deu.traineddata in $BEST,
# langdata_lstm files in $LANGDATA (Latin.unicharset, Greek.unicharset, radical-stroke.txt, deu/eng punc+numbers).
# Everything is written below <work dir>/train/<run name>; nothing goes into the repository.
set -euo pipefail

WORK=$1
LINES=$2
RUN=$3
MAX_ITER=$4
LR=${5:-0.0001}
CONTINUE=${6:-}
BEST=${BEST:-$WORK/../models/best}
LANGDATA=${LANGDATA:-$WORK/../langdata}
JOBS=${JOBS:-4}
START=deu
NAME=sci

OUT=$WORK/train/$RUN
mkdir -p "$OUT/checkpoints" "$OUT/start"

# 1. line packs: multi-page TIFF + box file -> one .lstmf per 250 lines (skipped when present)
find "$LINES" -name '*.gt.txt' | sort > "$OUT/gt.list"
python3 "$(dirname "$0")/pack_lines.py" "$LINES" "$LINES/packs" --jobs "$JOBS"
find "$LINES/packs" ${EXTRA_PACKS:-} -name '*.lstmf' | sort > "$OUT/all.lstmf"   # EXTRA_PACKS: more pack folders
python3 - "$OUT" <<'EOF2'
import random, sys
out = sys.argv[1]
files = open(f"{out}/all.lstmf").read().split()
random.Random(42).shuffle(files)
n_eval = max(1, len(files) // 40)
open(f"{out}/list.eval", "w").write("\n".join(files[:n_eval]) + "\n")
open(f"{out}/list.train", "w").write("\n".join(files[n_eval:]) + "\n")
print(f"{len(files)} packs, {n_eval} for evaluation")
EOF2

# 2. unicharset of the start model merged with the characters of the ground truth. With PROTO set (the
# <run>/data/sci/sci.traineddata of an earlier run), that alphabet is kept, so a checkpoint of that run fits.
if [ -n "${PROTO:-}" ]; then
  mkdir -p "$OUT/data/$NAME"
  cp "$PROTO" "$OUT/data/$NAME/$NAME.traineddata"
else
if [ ! -f "$OUT/start/$START.lstm" ]; then
  combine_tessdata -u "$BEST/$START.traineddata" "$OUT/start/$START." > /dev/null
fi
xargs cat < "$OUT/gt.list" > "$OUT/all-gt.txt"
unicharset_extractor --output_unicharset "$OUT/my.unicharset" --norm_mode 2 "$OUT/all-gt.txt" > /dev/null
merge_unicharsets "$OUT/start/$START.lstm-unicharset" "$OUT/my.unicharset" "$OUT/unicharset" > /dev/null

# 3. word list: the dictionaries of the German and English start models
if [ ! -f "$OUT/wordlist" ]; then
  for L in deu eng; do
    mkdir -p "$OUT/dict-$L"
    combine_tessdata -u "$BEST/$L.traineddata" "$OUT/dict-$L/$L." > /dev/null
    dawg2wordlist "$OUT/dict-$L/$L.lstm-unicharset" "$OUT/dict-$L/$L.lstm-word-dawg" "$OUT/dict-$L/words" > /dev/null
  done
  cat "$OUT/dict-deu/words" "$OUT/dict-eng/words" | sort -u > "$OUT/wordlist"
fi
cat "$LANGDATA/deu/deu.punc" "$LANGDATA/eng/eng.punc" | sort -u > "$OUT/punc"
cat "$LANGDATA/deu/deu.numbers" "$LANGDATA/eng/eng.numbers" | sort -u > "$OUT/numbers"
mkdir -p "$OUT/data/$NAME"
combine_lang_model --input_unicharset "$OUT/unicharset" --script_dir "$LANGDATA" --numbers "$OUT/numbers" \
  --puncs "$OUT/punc" --words "$OUT/wordlist" --output_dir "$OUT/data" --lang "$NAME" > "$OUT/combine.log" 2>&1
fi

# 4. training
if [ -n "$CONTINUE" ]; then
  # A checkpoint of another run: its stored learning rates are replaced by the given one.
  FROM=(--continue_from "$CONTINUE" --reset_learning_rate)
else
  FROM=(--continue_from "$OUT/start/$START.lstm" --old_traineddata "$BEST/$START.traineddata")
fi
lstmtraining --debug_interval 0 --traineddata "$OUT/data/$NAME/$NAME.traineddata" "${FROM[@]}" \
  --learning_rate "$LR" --model_output "$OUT/checkpoints/$NAME" --train_listfile "$OUT/list.train" \
  --eval_listfile "$OUT/list.eval" --max_iterations "$MAX_ITER" --target_error_rate 0.002 2>&1 | tee -a "$OUT/train.log"

# 5. models: float ("best") and integer ("fast")
lstmtraining --stop_training --continue_from "$OUT/checkpoints/${NAME}_checkpoint" \
  --traineddata "$OUT/data/$NAME/$NAME.traineddata" --model_output "$OUT/$NAME-float.traineddata"
lstmtraining --stop_training --convert_to_int --continue_from "$OUT/checkpoints/${NAME}_checkpoint" \
  --traineddata "$OUT/data/$NAME/$NAME.traineddata" --model_output "$OUT/$NAME.traineddata"
ls -la "$OUT"/*.traineddata
