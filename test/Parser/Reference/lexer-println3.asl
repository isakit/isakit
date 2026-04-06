// RUN: %aslkit --parse %s
constant msg = "Check out this haiku:\n\t\"old pond\n\tfrog leaps in\n\twater's sound\"";
func main () => integer begin println(msg); return 0; end;
