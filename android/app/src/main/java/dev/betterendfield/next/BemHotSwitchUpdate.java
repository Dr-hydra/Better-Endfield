package dev.betterendfield.next;

/** Single-worker transaction: never queue a prepared but superseded selection. */
final class BemHotSwitchUpdate {
    // Compatibility mode can change the active route without rewriting the package index.
    record Selection(String index, boolean compatibilityMode) {
        Selection(String index) { this(index, false); }
    }
    interface IndexReader { Selection read() throws Exception; }
    interface Preparer { String prepare(Selection selection) throws Exception; }
    interface Publisher { boolean queue(String configuration) throws Exception; }

    private Selection queued,prepared;
    private String preparedConfiguration;

    BemHotSwitchUpdate(Selection initial) { queued=initial; }

    boolean update(IndexReader reader,Preparer preparer,Publisher publisher) throws Exception {
        Selection candidate=reader.read();
        if(candidate.equals(queued)) {
            prepared=null;preparedConfiguration=null;return false;
        }
        if(!candidate.equals(prepared)) {
            prepared=null;preparedConfiguration=null;
            preparedConfiguration=preparer.prepare(candidate);
            prepared=candidate;
        }
        if(!candidate.equals(reader.read())) {
            prepared=null;preparedConfiguration=null;return false;
        }
        if(!publisher.queue(preparedConfiguration)) return false;
        queued=candidate;
        prepared=null;preparedConfiguration=null;
        return true;
    }
}
