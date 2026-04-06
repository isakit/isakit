// RUN: %aslkit --parse %s
constant msg = "old pond\nfrog leaps in\nwater's sound";
func main () => integer begin println(msg); return 0; end;
