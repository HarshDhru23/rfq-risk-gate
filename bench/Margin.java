package rfq;

import exchange.core2.core.common.CoreSymbolSpecification;
import exchange.core2.core.common.OrderAction;
import exchange.core2.core.common.PositionDirection;
import exchange.core2.core.common.SymbolPositionRecord;
import exchange.core2.core.common.SymbolType;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;
import org.openjdk.jmh.annotations.*;

@State(Scope.Thread)
@BenchmarkMode(Mode.AverageTime)
@OutputTimeUnit(TimeUnit.NANOSECONDS)
@Warmup(iterations = 5, time = 1)
@Measurement(iterations = 10, time = 1)
@Fork(1)
public class Margin {
    private static final int N = 4096;
    private final SymbolPositionRecord[] positions = new SymbolPositionRecord[N];
    private final OrderAction[] sides = new OrderAction[N];
    private final long[] sizes = new long[N];
    private final CoreSymbolSpecification symbol = CoreSymbolSpecification.builder()
        .type(SymbolType.FUTURES_CONTRACT).marginBuy(1).marginSell(1).build();

    @Param("margin.txt")
    public String input;

    @Setup
    public void setup() throws IOException {
        var lines = Files.readAllLines(Path.of(input));
        if (lines.size() != N) throw new IllegalArgumentException("Expected 4096 states");
        for (int i = 0; i < N; ++i) {
            var fields = lines.get(i).split(" ");
            long x = Long.parseLong(fields[0]);
            var p = new SymbolPositionRecord();
            p.direction = x == 0 ? PositionDirection.EMPTY
                : x > 0 ? PositionDirection.LONG : PositionDirection.SHORT;
            p.openVolume = Math.abs(x);
            p.pendingBuySize = Long.parseLong(fields[1]);
            p.pendingSellSize = Long.parseLong(fields[2]);
            positions[i] = p;
            long q = Long.parseLong(fields[3]);
            sides[i] = q > 0 ? OrderAction.BID : OrderAction.ASK;
            sizes[i] = Math.abs(q);
            long expected = Long.parseLong(fields[4]);
            long actual = p.calculateRequiredMarginForOrder(symbol, sides[i], sizes[i]);
            if (expected != actual) {
                throw new AssertionError("row " + (i + 1) + " expected " + expected + " observed " + actual);
            }
        }
    }

    @Benchmark
    @OperationsPerInvocation(N)
    public int check() {
        int accepted = 0;
        for (int i = 0; i < N; ++i) {
            long required = positions[i].calculateRequiredMarginForOrder(symbol, sides[i], sizes[i]);
            if (required == -1 || required <= 10) ++accepted;
        }
        return accepted;
    }
}
