package dev.betterendfield.next;

import java.io.IOException;
import java.nio.file.*;

/** A staged directory can be transiently busy immediately after closing its last stream. */
final class AtomicFiles {
    private AtomicFiles() {}

    static void publishDirectory(Path source, Path destination) throws IOException {
        for (int attempt = 0; ; ++attempt) {
            try {
                Files.move(source, destination, StandardCopyOption.ATOMIC_MOVE);
                return;
            } catch (AccessDeniedException busy) {
                if (attempt >= 2 || Thread.currentThread().isInterrupted()) throw busy;
                try { Thread.sleep(20L << attempt); }
                catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    throw busy;
                }
            }
        }
    }
}
