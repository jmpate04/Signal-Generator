frequency = 0.0

fcpu = 16000000
prescalers = [1, 8, 32, 64, 128, 256, 1024]
max_counter = 256
clock_ticks = 0

for prescaler in prescalers:
	print("Prescaler: %d, minimum frequency %f Hz, maximum frequency %f Hz" % (prescaler, fcpu/(max_counter*prescaler), fcpu/prescaler))

	print("  1 Clock Tick Resolution: %f seconds" % prescaler/fcpu)
