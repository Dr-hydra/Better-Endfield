package dev.betterendfield.next;

/** Single-worker transaction: never queue a prepared but superseded selection. */
final class BemHotSwitchUpdate<T> {
    interface IndexReader { String read() throws Exception; }
    interface Preparer<T> { T prepare(String index) throws Exception; }
    interface Publisher<T> { boolean queue(T configuration) throws Exception; }

    private String queuedIndex,preparedIndex;
    private T queued,preparedConfiguration;

    BemHotSwitchUpdate(String initialIndex,T initial) {
        queuedIndex=initialIndex;
        queued=initial;
    }
    T queued() { return queued; }
    void retryIncomplete() { queuedIndex=null; }

    boolean update(IndexReader reader,Preparer<T> preparer,Publisher<T> publisher) throws Exception {
        String candidate=reader.read();
        if(candidate.equals(queuedIndex)) {
            preparedIndex=null;preparedConfiguration=null;return false;
        }
        if(!candidate.equals(preparedIndex)) {
            preparedIndex=null;preparedConfiguration=null;
            preparedConfiguration=preparer.prepare(candidate);
            preparedIndex=candidate;
        }
        if(!candidate.equals(reader.read())) {
            preparedIndex=null;preparedConfiguration=null;return false;
        }
        if(!publisher.queue(preparedConfiguration)) return false;
        queuedIndex=candidate;
        queued=preparedConfiguration;
        preparedIndex=null;preparedConfiguration=null;
        return true;
    }
}
