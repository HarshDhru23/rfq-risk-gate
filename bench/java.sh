#!/usr/bin/env bash
set -euo pipefail
out=$(realpath "${1:?pass a result directory containing cases/margin.txt}")
peer="$PWD/third_party/exchange-core"
build="$PWD/build-jmh"
mkdir -p "$build"
if [[ $(git -C "$peer" rev-parse HEAD) != cbb3c198a8ec447e90e1a0b5670bfb54cebfddbe ]]; then
    echo "Expected the exchange-core revision in PLAN.md" >&2
    exit 1
fi
mvn -B -ntp -f "$peer/pom.xml" -Dmaven.test.skip=true -Dskip.it=true compile \
    dependency:build-classpath -DincludeScope=runtime -Dmdep.outputFile="$build/exchange.cp"
mvn -B -ntp -f bench/jmh.xml dependency:build-classpath -Dmdep.outputFile="$build/jmh.cp"
cp="$build:$peer/target/classes:$(cat "$build/exchange.cp"):$(cat "$build/jmh.cp")"
javac -cp "$cp" -proc:full -d "$build" bench/Margin.java
java -cp "$cp" org.openjdk.jmh.Main rfq.Margin -p "input=$out/cases/margin.txt" \
    -foe true -rf json -rff "$out/jmh.json"
