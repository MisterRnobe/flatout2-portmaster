import unittest

from scripts.ipad4_solver_profile import classify, records


class SolverProfileTest(unittest.TestCase):
    def setUp(self):
        self.ram = 0x40060000
        self.regs = [self.ram, 0x10000, 0x1fffff, self.ram + 0x800000] + [0]*9 + [0x43ffe000, 0, 0x40040000]

    def test_guest_offsets(self):
        self.assertEqual(classify('ldr', 'r6, [r0, r1]!', self.regs, 0, self.ram), 'objects_load')
        self.assertEqual(classify('ldr', 'r6, [r0, r2, lsl #2]', self.regs, 0, self.ram), 'scratch_load')
        self.assertEqual(classify('vstmia', 'r3!, {s0}', self.regs, 0, self.ram), 'scratch_store')
        self.assertEqual(classify('add', 'r6, r0, r1', self.regs, 0, self.ram), 'guest_pointer')

    def test_stack_literals_and_predicates(self):
        self.assertEqual(classify('vldr', 's3, [sp, #16]', self.regs, 0, self.ram), 'stack')
        self.assertEqual(classify('vldr', 's3, [pc, #-4]', self.regs, 0, self.ram), 'literal')
        self.assertEqual(classify('strne', 'r1, [r0]', self.regs, 1 << 30, self.ram), 'predicate_skip')

    def test_retry(self):
        block = ['Trace 0: 0x1 [0/40040000/0/0] step_rigid_bodies\n']
        for k in range(0, 16, 4):
            block.append(' '.join(f'R{i:02}={self.regs[i]:08x}' for i in range(k, k+4))+'\n')
        block.append('PSR=200001d3\n')
        retry = ['Stopped execution of TB chain before 0x1 [40040000] step_rigid_bodies\n']
        self.assertEqual(list(records(iter(block + retry + block))), [(0x40040000, self.regs, 0x200001d3)])
